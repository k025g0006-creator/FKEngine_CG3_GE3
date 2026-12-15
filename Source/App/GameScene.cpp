#include "GameScene.h"
#include "DirectXBase.h"
#include "Input.h"
#include "Logger.h"
#include "ModelManager.h"
#include "SceneId.h"
#include "SRVInformationManager.h"
#include "TextureManager.h"
#include "WinApp.h"
#ifdef USE_IMGUI
#include "imgui.h"
#endif
#include "StringUtility.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace
{
Model::ModelData MakeSphereModel()
{
    constexpr uint32_t subdivisions = 32;
    constexpr float pi = std::numbers::pi_v<float>;
    const float latitudeStep = pi / subdivisions;
    const float longitudeStep = 2.0f * pi / subdivisions;
    Model::ModelData model;
    model.material.textureFilePath = "Resources/monsterBall.png";
    model.vertices.reserve(subdivisions * subdivisions * 6);
    const auto vertex = [](float theta, float phi, float u, float v) -> Model::VertexData {
        const Vector3 position{std::cos(theta) * std::cos(phi), std::sin(theta), std::cos(theta) * std::sin(phi)};
        return { {position.x, position.y, position.z, 1.0f}, {u, v}, position };
    };
    for (uint32_t latitude = 0; latitude < subdivisions; ++latitude) {
        const float theta = -pi / 2.0f + static_cast<float>(latitude) * latitudeStep;
        const float v1 = 1.0f - static_cast<float>(latitude) / subdivisions;
        const float v2 = 1.0f - static_cast<float>(latitude + 1) / subdivisions;
        for (uint32_t longitude = 0; longitude < subdivisions; ++longitude) {
            const float phi = static_cast<float>(longitude) * longitudeStep + pi;
            const float u1 = static_cast<float>(longitude) / subdivisions;
            const float u2 = static_cast<float>(longitude + 1) / subdivisions;
            const auto a = vertex(theta, phi, u1, v1);
            const auto b = vertex(theta + latitudeStep, phi, u1, v2);
            const auto c = vertex(theta, phi + longitudeStep, u2, v1);
            const auto d = vertex(theta + latitudeStep, phi + longitudeStep, u2, v2);
            model.vertices.insert(model.vertices.end(), { a, b, d, a, d, c });
        }
    }
    return model;
}
}

bool GameScene::Initialize(const SceneContext& context)
{
    spriteBase_ = &context.spriteBase;
    window_ = &context.window;
    window_->AcceptFileDrops(true);
    directXBase_ = &context.directX;
    const bool smokeTest = context.smokeTest;
#ifdef USE_IMGUI
    usageTest_ = smokeTest && std::ranges::find(context.arguments, L"--usage-test") != context.arguments.end();
    usage_.Start(directXBase_->GetDevice()->GetAdapterLuid());
#endif
    auto& log = context.log;
    textureManager_ = TextureManager::GetInstance();
    InitializeModels();
    blenderFile_ = context.resourceDirectory.parent_path() / "Blender" / "scene.fkmesh";
    blenderTest_ = smokeTest && std::ranges::find(context.arguments, L"--blender-test") != context.arguments.end();
    autoReceive_ = !smokeTest || blenderTest_;
    if (smokeTest) {
        CheckModels(log);
        CheckDebugCamera(log);
    }

    textureManager_->LoadTexture("Resources/uvChecker.png");
    textureManager_->LoadTexture("Resources/circle.png");
    textureManager_->LoadTexture("Resources/monsterBall.png");
    if (smokeTest) { CheckTextures(log); }

    InitializeSprites();
    if (smokeTest) { CheckSprites(log); }
    const auto& planeTexture = planeModel_->GetModelData().material.textureFilePath;
    const std::array particleTextures{
        textureManager_->GetTextureIndexByFilePath("Resources/circle.png"),
        textureManager_->GetTextureIndexByFilePath(planeTexture.empty() ? "Resources/uvChecker.png" : planeTexture)
    };
    particleSystem_.Initialize(context.directX, context.srvManager, *textureManager_, particleTextures, log);
    auto& planeGroup = particleSystem_.GetGroupSettings(kPlaneParticles);
    planeGroup.position = {3.0f, 1.0f, 0.0f};
    planeGroup.autoEmit = false;
    srvManager_ = &context.srvManager;
#ifdef FK_ENABLE_EFFEKSEER
    const auto effectPath = context.resourceDirectory / "Effekseer/CosmicMist/CosmicMist.efkefc";
    if (!cosmicMist_.Initialize(directXBase_->GetDevice().Get(), directXBase_->GetCommandQueue(),
        DirectXBase::kBackBufferCount, directXBase_->GetCurrentBackBuffer()->GetDesc(),
        DirectXBase::kRenderTargetFormat, DirectXBase::kDepthStencilFormat, effectPath.u16string().c_str(), 0.4f)) {
        Logger::Log(log, "CosmicMist: failed to initialize Effekseer or load the effect.");
        if (smokeTest) { return false; }
    }
    if (smokeTest) {
        if (!cosmicMist_.Play(cosmicMistPosition_.x, cosmicMistPosition_.y, cosmicMistPosition_.z)) { return false; }
        Logger::Log(log, "Effekseer smoke: CosmicMist loaded and started.");
    }
#endif
    return InitializeAudio(context);
}

bool GameScene::InitializeAudio(const SceneContext& context)
{
    audio_ = context.smokeTest ? nullptr : context.audio;
    log_ = &context.log;
    if (audio_ && context.masterVoice) {
        const HRESULT result = alarm_.InitializeSpatialSe(*context.masterVoice);
        if (FAILED(result)) {
            Logger::Log(*log_, std::format("Spatial SE output unavailable (0x{:08X}).", static_cast<unsigned>(result)));
        }
    }
    auto sePath = context.resourceDirectory / "Alarm01.mp3";
    std::filesystem::path bgmPath;
    for (std::size_t index = 0; index < context.arguments.size(); ++index) {
        const auto& argument = context.arguments[index];
        if (argument == L"--spatial-se") { spatialSeEnabled_ = alarm_.CanSpatializeSe(); }
        if (argument == L"--sound" || argument == L"--bgm") {
            if (++index == context.arguments.size()) {
                Logger::Log(*log_, "An audio option is missing its file path.");
                return false;
            }
            auto& path = argument == L"--bgm" ? bgmPath : sePath;
            path = context.arguments[index];
        }
    }

    loadResult_ = alarm_.Load(sePath);
    if (const auto* format = alarm_.GetFormat()) {
        Logger::Log(*log_, std::format("Sound decoded: {} Hz, {} ch, {} bits per sample.",
            format->nSamplesPerSec, format->nChannels, format->wBitsPerSample));
    } else {
        Logger::Log(*log_, std::format("Sound load failed (0x{:08X}).", static_cast<unsigned>(loadResult_)));
    }
    if (!bgmPath.empty()) {
        bgmLoadResult_ = bgm_.Load(bgmPath);
        if (FAILED(bgmLoadResult_)) {
            Logger::Log(*log_, std::format("BGM load failed (0x{:08X}).", static_cast<unsigned>(bgmLoadResult_)));
        } else {
            Logger::Log(*log_, "BGM decoded.");
            if (audio_) {
                const HRESULT result = bgm_.PlayBgm(audio_);
                if (FAILED(result)) {
                    Logger::Log(*log_, std::format("BGM playback failed (0x{:08X}).", static_cast<unsigned>(result)));
                }
            }
        }
    }
#ifdef USE_IMGUI
    soundDirectory_ = context.resourceDirectory;
    RefreshSoundFiles();
    selectedSe_ = sePath;
    selectedBgm_ = bgmPath;
    if (SUCCEEDED(loadResult_)) { loadedSe_ = sePath; }
    if (SUCCEEDED(bgmLoadResult_)) { loadedBgm_ = bgmPath; }
#endif
    PlaySe();
    return true;
}

HRESULT GameScene::PlaySe()
{
    if (!audio_ || !alarm_.GetFormat()) { return E_FAIL; }
    auto& activeCamera = cameras_.GetActiveCamera();
    activeCamera.Update();
    const auto& listenerCamera = isDebugCameraActive_ ? debugCamera_.GetViewCamera() : activeCamera;
    HRESULT result = UpdateSeSpatialization(listenerCamera);
    if (SUCCEEDED(result)) { result = alarm_.PlaySe(audio_); }
    if (FAILED(result)) {
        Logger::Log(*log_, std::format("SE playback failed (0x{:08X}).", static_cast<unsigned>(result)));
    }
    return result;
}

HRESULT GameScene::UpdateSeSpatialization(const ViewCamera& camera)
{
    if (!spatialSeEnabled_) { return alarm_.SetSeSpatialization(std::nullopt); }
    const auto& world = camera.GetWorldMatrix().m;
    spatialSeSettings_.listenerPosition = camera.GetWorldPosition();
    spatialSeSettings_.listenerForward = {world[2][0], world[2][1], world[2][2]};
    spatialSeSettings_.listenerUp = {world[1][0], world[1][1], world[1][2]};
    return alarm_.SetSeSpatialization(spatialSeSettings_);
}

bool GameScene::DidSmokeTestPass() const
{
    return SUCCEEDED(loadResult_) && SUCCEEDED(bgmLoadResult_);
}

void GameScene::InitializeModels()
{
    modelManager_ = ModelManager::GetInstance();
    modelManager_->Initialize(directXBase_);
    modelManager_->LoadModel("plane.obj");
    modelManager_->LoadModel("terrain.obj");
    planeModel_ = modelManager_->FindModel("plane.obj");
    terrainModel_ = modelManager_->FindModel("terrain.obj");
    auto& defaultCamera = cameras_.AddCamera("標準");
    defaultCamera.SetTranslate({0.0f, 6.0f, -16.0f});
    defaultCamera.SetRotate({0.38f, 0.0f, 0.0f});
    defaultCamera.Update();
    auto& sideCamera = cameras_.AddCamera("斜め");
    sideCamera.SetTranslate({12.0f, 6.0f, -15.0f});
    sideCamera.SetRotate({0.3f, -0.65f, 0.0f});
    sideCamera.Update();
    auto& overheadCamera = cameras_.AddCamera("俯瞰");
    overheadCamera.SetTranslate({0.0f, 20.0f, -7.0f});
    overheadCamera.SetRotate({1.2f, 0.0f, 0.0f});
    overheadCamera.Update();

    planeObject_.Initialize(directXBase_, &defaultCamera);
    planeObject_.SetModel("plane.obj");
    terrainObject_.Initialize(directXBase_, &defaultCamera);
    terrainObject_.SetModel("terrain.obj");
    terrainObject_.GetTransform() = {}; // 地形は原点・等倍のまま描く。
    sphereAppearance_.Initialize(modelManager_->GetModelBase(), MakeSphereModel());
    sphereObject_.Initialize(directXBase_, &defaultCamera);
    sphereObject_.SetModel(&sphereAppearance_);
    sphereObject_.GetDirectionalLight().direction = Vector3::Normalize({0.65f, -1.0f, 0.4f});
    sphereObject_.GetDirectionalLight().intensity = 1.0f;
    secondSphere_.Initialize(directXBase_, &defaultCamera);
    secondSphere_.SetModel(&sphereAppearance_);
    secondSphere_.SetTranslate({3.0f, 1.0f, 0.0f});
    debugCamera_.Initialize(WinApp::kClientWidth, WinApp::kClientHeight);
    debugCamera_.SetTranslation(defaultCamera.GetTranslate());
}

void GameScene::InitializeSprites()
{
    CreateSprite(spriteTextures[0], {16.0f, 16.0f}, {160.0f, 160.0f});
    CreateSprite(spriteTextures[1], {192.0f, 16.0f}, {96.0f, 96.0f});
}

Sprite& GameScene::CreateSprite(const std::string& texture, const Vector2& position, const Vector2& size)
{
    auto sprite = std::make_unique<Sprite>();
    if (texture.empty()) { sprite->Initialize(spriteBase_); }
    else { sprite->Initialize(spriteBase_, texture); }
    sprite->SetPosition(position);
    sprite->SetSize(size);
    Sprite& result = *sprite;
    sprites_.push_back(std::move(sprite));
    return result;
}

Sprite& GameScene::DuplicateSprite(std::size_t index)
{
    const Sprite& source = *sprites_.at(index);
    Sprite& copy = CreateSprite(source.GetTextureFilePath(),
        { source.GetPosition().x + 16.0f, source.GetPosition().y + 16.0f }, source.GetSize());
    copy.SetRotation(source.GetRotation());
    copy.SetColor(source.GetColor());
    copy.SetAnchorPoint(source.GetAnchorPoint());
    copy.SetFlipX(source.GetFlipX());
    copy.SetFlipY(source.GetFlipY());
    copy.SetTextureLeftTop(source.GetTextureLeftTop());
    copy.SetTextureSize(source.GetTextureSize());
    copy.SetUVPosition(source.GetUVPosition());
    copy.SetUVScale(source.GetUVScale());
    copy.SetUVRotation(source.GetUVRotation());
    return copy;
}

void GameScene::ImportDroppedImages()
{
    const auto files = window_->TakeDroppedFiles();
    if (files.empty()) { return; }
    size_t added = 0;
    std::string error;
    const float width = spriteBase_->GetScreenWidth();
    const float height = spriteBase_->GetScreenHeight();
    for (const auto& file : files) {
        if (sprites_.size() >= kMaxSpriteCount) {
            error = "スプライトの上限に達しました。";
            break;
        }
        const auto ext = file.path.extension().wstring();
        if (_wcsicmp(ext.c_str(), L".png") && _wcsicmp(ext.c_str(), L".jpg") &&
            _wcsicmp(ext.c_str(), L".jpeg") && _wcsicmp(ext.c_str(), L".bmp")) {
            error = "PNG・JPEG・BMP の画像を選んでください。";
            continue;
        }
        try {
            const auto path = StringUtility::ConvertString(file.path.native());
            const auto before = textureManager_->GetTextureCount();
            textureManager_->LoadTexture(path);
            const auto index = textureManager_->GetTextureIndexByFilePath(path);
            // 既存モデルやパーティクルと共有している画像は解放対象にしない。
            if (textureManager_->GetTextureCount() > before) { importedTextures_.push_back(index); }
            const auto& metadata = textureManager_->GetMetadata(index);
            const float scale = std::min({1.0f, width / float(metadata.width), height / float(metadata.height)});
            const Vector2 size{std::min(width, float(metadata.width) * scale),
                               std::min(height, float(metadata.height) * scale)};
            const float offset = 20.0f * float(added % 10);
            float x = file.x, y = file.y;
#ifdef USE_IMGUI
            x = (x - sceneView_.x) * width / sceneView_.width;
            y = (y - sceneView_.y) * height / sceneView_.height;
            if (x < 0 || x > width || y < 0 || y > height) {
                x = width * 0.5f;
                y = height * 0.5f;
            }
#endif
            const Vector2 position{std::clamp(x + offset - size.x * 0.5f, 0.0f, width - size.x),
                                   std::clamp(y + offset - size.y * 0.5f, 0.0f, height - size.y)};
            auto sprite = std::make_unique<Sprite>();
            sprite->Initialize(spriteBase_, index);
            sprite->SetPosition(position);
            sprite->SetSize(size);
            sprites_.push_back(std::move(sprite));
            showSprites_ = true;
            soloBlender_ = false;
            focusSprites_ = true;
            ++added;
        } catch (const std::exception& e) {
            error = "読み込み失敗: " + StringUtility::ConvertString(file.path.filename().native());
            if (log_) { Logger::Log(*log_, e.what()); }
        }
    }
    dropStatus_ = std::format("{} 枚を配置しました。{}", added, error);
}

void GameScene::ReleaseUnusedImages()
{
    std::erase_if(importedTextures_, [this](uint32_t index) {
        for (const auto& mesh : blender_.meshes) {
            for (const auto& part : mesh.parts) {
                if (part->model.GetTextureIndex() == index) { return false; }
            }
        }
        for (const auto& sprite : sprites_) {
            if (sprite->GetTextureIndex() == index) { return false; }
        }
        textureManager_->UnloadTexture(index);
        return true;
    });
}

void GameScene::ReceiveBlender(bool force)
{
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(blenderFile_, error);
    if (error) {
        if (force) { blenderStatus_ = "送信データがありません。Blender から送信してください。"; }
        return;
    }
    if (!force && stamp == blenderStamp_) { return; }
    blenderStamp_ = stamp;
    try {
        const bool first = blender_.meshes.empty();
        blender_.Load(blenderFile_, *modelManager_->GetModelBase(), cameras_.GetActiveCamera(), importedTextures_);
        if (first) { soloBlender_ = true; }
        blenderStatus_ = std::format("{} 個のメッシュを受信しました。", blender_.meshes.size());
#ifdef USE_IMGUI
        selected_ = Item::Blender;
        selectedIndex_ = 0;
#endif
        if (log_) { Logger::Log(*log_, "Blender link: " + blenderStatus_); }
    } catch (const std::exception& e) {
        blenderStatus_ = "読み込み失敗: " + std::string(e.what());
        if (log_) { Logger::Log(*log_, blenderStatus_); }
    }
    ReleaseUnusedImages();
}

void GameScene::UpdateInput(const Input& input, long mouseX, long mouseY, bool isLeftMouseDown)
{
#ifdef USE_IMGUI
    if (ImGui::GetIO().WantCaptureKeyboard) { return; }
    if (input.TriggerKey(DIK_F5)) { preview_ = !preview_; }
    if (ImGui::GetIO().WantCaptureMouse || dragging_) {
        isLeftMouseDown = false;
    }
#else
    ImportDroppedImages();
    if (input.TriggerKey(DIK_ESCAPE)) {
        ReturnToTitle();
        return;
    }
#endif
    if (input.TriggerKey(DIK_SPACE)) { PlaySe(); }
#ifdef FK_ENABLE_EFFEKSEER
    if (input.TriggerKey(DIK_F3)) {
        cosmicMist_.Play(cosmicMistPosition_.x, cosmicMistPosition_.y, cosmicMistPosition_.z);
    }
#endif
    // デバッグカメラのON/OFF切り替え
    if (input.TriggerKey(DIK_F1))
    {
        isDebugCameraActive_ = !isDebugCameraActive_;
    }

    if (input.TriggerKey(DIK_F2))
    {
        cameras_.SetActiveCamera((cameras_.GetActiveIndex() + 1) % cameras_.GetCameraCount());
        isDebugCameraActive_ = false;
    }

    // デバッグカメラの更新処理
    if (isDebugCameraActive_)
    {
        debugCamera_.Update(&input, mouseX, mouseY, isLeftMouseDown);
    }
}

void GameScene::ReturnToTitle()
{
    RequestSceneChange(SceneId::Title);
}

void GameScene::Update(float deltaTime)
{
    blenderTimer_ -= deltaTime;
    if (autoReceive_ && blenderTimer_ <= 0) {
        blenderTimer_ = 0.5f;
        ReceiveBlender(false);
    }
    // オブジェクトとParticleの更新前に、選択中のカメラの行列を確定する。
    auto& activeCamera = cameras_.GetActiveCamera();
    activeCamera.Update();
    const ViewCamera& renderCamera = isDebugCameraActive_ ? debugCamera_.GetViewCamera() : activeCamera;
    if (spatialSeEnabled_) {
        const HRESULT result = UpdateSeSpatialization(renderCamera);
        if (FAILED(result)) {
            spatialSeEnabled_ = false;
            alarm_.SetSeSpatialization(std::nullopt);
            Logger::Log(*log_, std::format("Spatial SE update failed (0x{:08X}).", static_cast<unsigned>(result)));
        }
    }
    particleSystem_.Update(renderCamera, deltaTime);
#ifdef FK_ENABLE_EFFEKSEER
    cosmicMist_.Update(deltaTime, renderCamera.GetViewMatrix().m, renderCamera.GetProjectionMatrix().m);
#endif

    auto* materialData = &sphereAppearance_.GetMaterial();
    const auto& directionalLightData = sphereObject_.GetDirectionalLight();
    const auto& pointLightData = sphereObject_.GetPointLight();
    const auto& spotLightData = sphereObject_.GetSpotLight();
    materialData->uvTransform = Math::MakeIdentity4x4();

    // ImGuiでの色変更
    materialData->color.x = colorArray_[0];
    materialData->color.y = colorArray_[1];
    materialData->color.z = colorArray_[2];
    materialData->color.w = colorArray_[3];

    planeObject_.GetTransform() = sphereObject_.GetTransform();
    planeModel_->SetTexture(useMonsterBall_ ? planeModel_->GetModelData().material.textureFilePath : "Resources/uvChecker.png");
    for (Object3DBase* object : { &sphereObject_, &planeObject_, &terrainObject_, &secondSphere_ }) {
        if (object != &sphereObject_) {
            // 既存のUI操作を全モデルへ反映。バッファ自体は個別に所有する。
            object->GetModel()->GetMaterial() = *materialData;
            object->GetDirectionalLight() = directionalLightData;
            object->GetPointLight() = pointLightData;
            object->GetSpotLight() = spotLightData;
        }
        object->SetCamera(&renderCamera);
        object->Update();
    }
    for (auto& mesh : blender_.meshes) {
        if (!mesh.visible) { continue; }
        for (auto& part : mesh.parts) {
            auto& object = part->object;
            object.GetTransform() = mesh.transform;
            object.GetDirectionalLight() = directionalLightData;
            object.GetPointLight() = pointLightData;
            object.GetSpotLight() = spotLightData;
            object.SetCamera(&renderCamera);
            object.Update();
        }
    }
    if (showSprites_) {
        for (const auto& sprite : sprites_) { sprite->Update(); }
        if (deferredSmokeSprite_) { deferredSmokeSprite_->Update(); }
    }
}

void GameScene::Draw()
{
    std::array<const Object3DBase*, 4 + BlenderScene::kMaxParts> objects{};
    size_t count = 0;
    if (!soloBlender_) {
        objects[count++] = &terrainObject_;
        if (!useInstancing_) { objects[count++] = &planeObject_; }
        if (showBall_) {
            objects[count++] = &sphereObject_;
            objects[count++] = &secondSphere_;
        }
    }
    for (const auto& mesh : blender_.meshes) {
        if (!mesh.visible) { continue; }
        for (const auto& part : mesh.parts) { objects.at(count++) = &part->object; }
    }
    const auto visible = std::span(objects).first(count);
    sphereObject_.DrawShadowMap(*srvManager_, visible, shadows_);
#ifdef USE_IMGUI
    BindSceneView();
#endif
    planeObject_.SetCommonRenderState(static_cast<BlendMode>(currentBlendMode_));
    for (const auto* object : visible) { object->Draw(); }
    if (soloBlender_) { return; }

    if (useInstancing_) { particleSystem_.Draw(*planeModel_, sphereAppearance_.GetMaterial()); }

#ifdef FK_ENABLE_EFFEKSEER
    if (cosmicMist_.Draw(directXBase_->GetCommandList().Get(), directXBase_->GetCurrentBackBuffer())) {
        // SpriteとImGuiでエンジンのディスクリプターヒープを使う。
        srvManager_->PreDraw();
#ifdef USE_IMGUI
        BindSceneView();
#endif
    }
#endif

    // 3DとParticleの後に、深度を使わないSprite専用パイプラインで描画する。
    if (showSprites_) {
        // Sprite全体の描画ルールを1回設定し、その後に各Spriteを描画する。
        spriteBase_->SetCommonRenderState();
        for (const auto& sprite : sprites_) { sprite->Draw(); }
        if (deferredSmokeSprite_) { deferredSmokeSprite_->Draw(); }
    }
}

void GameScene::Finalize()
{
    alarm_.Unload();
    bgm_.Unload();
    audio_ = nullptr;
    log_ = nullptr;
    particleSystem_.Finalize();
    sprites_.clear();
    blender_.meshes.clear();
    ReleaseUnusedImages();
    if (window_) { window_->AcceptFileDrops(false); }
    deferredSmokeSprite_.reset();
    secondSphere_.Finalize();
    sphereObject_.Finalize();
    planeObject_.Finalize();
    terrainObject_.Finalize();
    sphereAppearance_.Finalize();
    ModelManager::Finalize();
    // 残りのComPtrはGameSceneの破棄時に解放される。
}
