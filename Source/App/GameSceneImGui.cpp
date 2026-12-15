#include "GameScene.h"

#ifdef USE_IMGUI
#include "TextureManager.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace
{
const char* const kBlendModeNames[] = { "なし", "通常", "加算", "減算", "乗算", "スクリーン" };
const char* const kSpriteTextureNames[] = { "UVチェッカー", "モンスターボール画像", "円形画像", "草", "フェンス", "画像なし" };

}

void GameScene::DrawTransform(FKEngine::Transform& transform)
{
    ImGui::SeparatorText("トランスフォーム");
    auto axes = [](const char* label, Vector3& value, float speed, bool angle, bool scale) {
        ImGui::PushID(label);
        ImGui::TextDisabled("%s", label);
        const float width = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
        constexpr ImU32 colors[] = {IM_COL32(234, 54, 65, 255), IM_COL32(36, 178, 104, 255), IM_COL32(40, 107, 255, 255)};
        float* fields[] = {&value.x, &value.y, &value.z};
        for (int i = 0; i < 3; ++i) {
            if (i) { ImGui::SameLine(); }
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(std::max(1.0f, width));
            const auto pos = ImGui::GetCursorScreenPos();
            if (angle) {
                ImGui::SliderAngle("##value", fields[i], -360, 360, "%.1f°");
            } else {
                ImGui::DragFloat("##value", fields[i], speed, scale ? 0.01f : 0.0f, scale ? 10.0f : 0.0f, "%.2f");
            }
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddText({pos.x + 6, pos.y + ImGui::GetStyle().FramePadding.y}, colors[i],
                i == 0 ? "X" : i == 1 ? "Y" : "Z");
            ImGui::PopID();
        }
        ImGui::PopID();
    };
    axes("位置", transform.translate, 0.05f, false, false);
    axes("回転", transform.rotate, 0, true, false);
    axes("スケール", transform.scale, 0.01f, false, true);
    float uniformScale = transform.scale.x;
    if (ImGui::DragFloat("全体の大きさ", &uniformScale, 0.01f, 0.01f, 10.0f)) {
        transform.scale = { uniformScale, uniformScale, uniformScale };
    }
}

namespace
{
std::vector<std::filesystem::path> FindSoundFiles(const std::filesystem::path& directory)
{
    std::vector<std::filesystem::path> files;
    std::error_code error;
    const std::filesystem::recursive_directory_iterator end;
    for (std::filesystem::recursive_directory_iterator it(directory,
        std::filesystem::directory_options::skip_permission_denied, error); !error && it != end; it.increment(error))
    {
        if (!it->is_regular_file(error))
        {
            continue;
        }
        const auto extension = it->path().extension();
        if (_wcsicmp(extension.c_str(), L".mp3") == 0 || _wcsicmp(extension.c_str(), L".wav") == 0) 
        {
            files.push_back(it->path());
        }
    }
    std::ranges::sort(files);
    return files;
}

void DrawSoundControls(const char* label, Sound& sound, IXAudio2* audio,
    const std::vector<std::filesystem::path>& files, const std::filesystem::path& directory,
    std::filesystem::path& selected, std::filesystem::path& loaded, bool loop, std::string& status, const auto& play)
{
    ImGui::PushID(label);
    const auto preview = selected.filename().u8string();
    if (ImGui::BeginCombo("音源", selected.empty() ? "音源を選択" : reinterpret_cast<const char*>(preview.c_str())))
    {
        for (const auto& path : files) 
        {
            const auto name = path.lexically_relative(directory).generic_u8string();
            if (ImGui::Selectable(reinterpret_cast<const char*>(name.c_str()), path == selected)) { selected = path; }
        }
        ImGui::EndCombo();
    }
    float bassBoost = sound.GetBassBoostDb(loop);
    if (ImGui::SliderFloat("低音ブースト", &bassBoost, 0.0f, Sound::kMaxBassBoostDb, "%.1f dB",
        ImGuiSliderFlags_AlwaysClamp))
    {
        const HRESULT result = sound.SetBassBoostDb(bassBoost, loop);
        status = SUCCEEDED(result) ? "低音ブーストを設定しました"
            : std::format("低音ブーストを設定できませんでした (0x{:08X})", static_cast<unsigned>(result));
    }
    ImGui::BeginDisabled(!audio || selected.empty());
    if (ImGui::Button(loop ? "ループ再生" : "再生")) 
    {
        HRESULT result = S_OK;
        if (selected != loaded) 
        {
            result = sound.Load(selected);
            if (SUCCEEDED(result))
            {
                loaded = selected;
            }
        }
        if (SUCCEEDED(result))
        { 
            result = play();
        }
        if (result == S_FALSE)
        {
            status = "低音ブーストを適用できなかったため、元の音で再生しました";
        }
        else
        {
            status = SUCCEEDED(result) ? "再生しました"
                : std::format("再生できませんでした (0x{:08X})", static_cast<unsigned>(result));
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("停止")) 
    {
        sound.Stop();
        status = "停止しました";
    }
    ImGui::TextUnformatted(status.c_str());
    ImGui::PopID();
}
}

void GameScene::DrawEffectSettings()
{
#ifdef FK_ENABLE_EFFEKSEER
    if (cosmicMist_.IsReady()) {
        ImGui::DragFloat3("再生位置", &cosmicMistPosition_.x, 0.05f);
        if (ImGui::Button("再生（F3）")) {
            cosmicMist_.Play(cosmicMistPosition_.x, cosmicMistPosition_.y, cosmicMistPosition_.z);
        }
    } else {
        ImGui::TextWrapped("エフェクトを読み込めませんでした。");
    }
#else
    ImGui::TextWrapped("Effekseer SDKを有効にしてビルドすると再生できます。");
#endif
}

void GameScene::RefreshSoundFiles()
{
    soundFiles_ = FindSoundFiles(soundDirectory_);
}

void GameScene::DrawSoundSettings(bool loop)
{
    if (ImGui::Button("音源一覧を更新")) { RefreshSoundFiles(); }
    if (loop) {
        DrawSoundControls("BGM", bgm_, audio_, soundFiles_, soundDirectory_,
            selectedBgm_, loadedBgm_, true, bgmStatus_, [this] { return bgm_.PlayBgm(audio_); });
    } else {
        ImGui::SeparatorText("立体音響");
        if (alarm_.CanSpatializeSe()) {
            if (ImGui::Checkbox("3D効果音を使う", &spatialSeEnabled_) && !spatialSeEnabled_) {
                if (FAILED(alarm_.SetSeSpatialization(std::nullopt))) {
                    spatialSeEnabled_ = true;
                    seStatus_ = "通常の出力に切り替えられませんでした";
                }
            }
            if (spatialSeEnabled_) {
                ImGui::TextUnformatted("聞き手：使用中のカメラ");
                ImGui::DragFloat3("音源の位置", &spatialSeSettings_.emitterPosition.x, 0.1f);
                ImGui::DragFloat("減衰が始まる距離", &spatialSeSettings_.fullVolumeDistance, 0.1f,
                    0.1f, 1000.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
            }
        } else {
            ImGui::TextWrapped("現在の音声出力では3D効果音を利用できません。");
        }
        DrawSoundControls("効果音", alarm_, audio_, soundFiles_, soundDirectory_,
            selectedSe_, loadedSe_, false, seStatus_, [this] { return PlaySe(); });
    }
}

void GameScene::DrawParticleSettings()
{
    auto& settings = particleSystem_.GetSettings();
    ImGui::Combo("合成方法", &settings.blendMode, kBlendModeNames, IM_ARRAYSIZE(kBlendModeNames));
    ImGui::Checkbox("ビルボード表示", &settings.useBillboard);
    ImGui::Checkbox("更新する", &settings.updateParticles);
    ImGui::Checkbox("パーティクルのインスタンシング", &useInstancing_);
    ImGui::SeparatorText("加速度フィールド");
    ImGui::Checkbox("加速度フィールドを使う", &settings.useAccelerationField);
    ImGui::DragFloat3("加速度", &settings.acceleration.x, 0.1f);
    ImGui::DragFloat3("影響範囲 最小", &settings.accelerationArea.min.x, 0.05f);
    ImGui::DragFloat3("影響範囲 最大", &settings.accelerationArea.max.x, 0.05f);
}

void GameScene::DrawParticleGroupSettings(std::size_t groupIndex)
{
    auto& group = particleSystem_.GetGroupSettings(groupIndex);
    ImGui::Image(particleSystem_.GetTextureHandle(groupIndex).ptr, ImVec2(64.0f, 64.0f));
    ImGui::DragFloat3("発生位置", &group.position.x, 0.05f, -100.0f, 100.0f);
    ImGui::DragInt("発生数", &group.emissionCount, 1.0f, 0, static_cast<int>(ParticleSystem::kMaxParticlesPerGroup),
        "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::Checkbox("自動発生", &group.autoEmit);
    if (group.autoEmit) {
        ImGui::DragFloat("発生間隔", &group.emissionInterval, 0.01f, 0.05f, 5.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    }
    if (ImGui::Button("パーティクルを追加")) { particleSystem_.Emit(groupIndex); }
    ImGui::Text("表示中: %u / %u", particleSystem_.GetInstanceCount(groupIndex), ParticleSystem::kMaxParticlesPerGroup);
}

void GameScene::DrawModelSettings()
{
    ImGui::ColorEdit4("色", colorArray_);
    ImGui::Combo("合成方法", &currentBlendMode_, kBlendModeNames, IM_ARRAYSIZE(kBlendModeNames));
    ImGui::Checkbox("モンスターボールを表示", &showBall_);
}

void GameScene::DrawSecondSphereSettings()
{
    const char* modelChoices[] = { "球（共有モデル）", "plane.obj", "terrain.obj" };
    int selectedModel = secondSphere_.GetModel() == planeModel_ ? 1 : secondSphere_.GetModel() == terrainModel_ ? 2 : 0;
    if (ImGui::Combo("モデル", &selectedModel, modelChoices, IM_ARRAYSIZE(modelChoices))) {
        if (selectedModel == 0) { secondSphere_.SetModel(&sphereAppearance_); }
        else { secondSphere_.SetModel(selectedModel == 1 ? "plane.obj" : "terrain.obj"); }
    }
}

void GameScene::DrawLightingSettings()
{
    auto* materialData = &sphereAppearance_.GetMaterial();
    auto* directionalLightData = &sphereObject_.GetDirectionalLight();
    auto* pointLightData = &sphereObject_.GetPointLight();
    auto* spotLightData = &sphereObject_.GetSpotLight();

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
    using ShadowFilter = Object3DBase::ShadowSettings::Filter;
    int filter = static_cast<int>(shadows_.filter);
    const char* filters[] = {"軽量 (1回)", "バランス (4回)", "高品質 (9回)"};
    if (ImGui::Combo("影の品質", &filter, filters, IM_ARRAYSIZE(filters))) {
        shadows_.filter = static_cast<ShadowFilter>(filter);
    }
    ImGui::SliderFloat("影の濃さ", &shadows_.strength, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::BeginDisabled(shadows_.filter == ShadowFilter::Fast);
    ImGui::SliderFloat("影の柔らかさ", &shadows_.softness, 0.0f, 2.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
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
    float maxFalloffStartAngle = spotConeAngleDegrees - 0.1f;
    spotFalloffStartAngle = std::clamp(spotFalloffStartAngle, 0.0f,
        maxFalloffStartAngle * std::numbers::pi_v<float> / 180.0f);
    ImGui::SliderAngle("減衰開始角度", &spotFalloffStartAngle, 0.0f, maxFalloffStartAngle);
    spotLightData->cosFalloffStart = std::cos(spotFalloffStartAngle);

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
}

void GameScene::DrawSpriteCollectionSettings()
{
    ImGui::Checkbox("スプライトを表示", &showSprites_);
    ImGui::Text("読み込み済み画像：%d（同じ画像は共有）", int(textureManager_->GetTextureCount()));
    ImGui::Text("生成数：%d / %d", int(sprites_.size()), int(kMaxSpriteCount));
    ImGui::Combo("追加する画像", &newSpriteTexture_, kSpriteTextureNames, IM_ARRAYSIZE(kSpriteTextureNames));
    ImGui::SliderInt("一度に生成する枚数", &spriteCreateCount_, 1, 20);
    ImGui::BeginDisabled(sprites_.size() >= kMaxSpriteCount);
    if (ImGui::Button("スプライトを追加")) {
        for (int index = 0; index < spriteCreateCount_ && sprites_.size() < kMaxSpriteCount; ++index) {
            const size_t number = sprites_.size();
            CreateSprite(newSpriteTexture_ == int(spriteTextures.size()) ? std::string{} : spriteTextures[newSpriteTexture_],
                { 16.0f + float(number % 6) * 144.0f, 16.0f + float((number / 6) % 4) * 144.0f },
                { 128.0f, 128.0f });
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(sprites_.empty());
    if (ImGui::Button("すべてのスプライトを削除")) {
        sprites_.clear();
        ReleaseUnusedImages();
        dropStatus_.clear();
    }
    ImGui::EndDisabled();
}

void GameScene::DrawSpriteSettings(std::size_t index)
{
    ImGui::BeginDisabled(sprites_.size() >= kMaxSpriteCount);
    if (ImGui::Button("複製")) {
        DuplicateSprite(index);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("削除")) {
        // 前フレームのGPU処理はDirectXBase::PostDrawで完了待ち済み。
        sprites_.erase(sprites_.begin() + static_cast<std::ptrdiff_t>(index));
        ReleaseUnusedImages();
        dropStatus_.clear();
        return;
    }
    Sprite& editedSprite = *sprites_[index];
    int currentTexture = editedSprite.HasTexture() ? -1 : int(spriteTextures.size());
    for (int textureIndex = 0; textureIndex < int(spriteTextures.size()); ++textureIndex) {
        if (editedSprite.GetTextureFilePath() == spriteTextures[textureIndex]) { currentTexture = textureIndex; break; }
    }
    if (ImGui::BeginCombo("画像", currentTexture < 0 ? "取り込み画像" : kSpriteTextureNames[currentTexture])) {
        for (int i = 0; i < IM_ARRAYSIZE(kSpriteTextureNames); ++i) {
            if (ImGui::Selectable(kSpriteTextureNames[i], currentTexture == i)) {
                if (i == int(spriteTextures.size())) { editedSprite.SetTextureIndex(UINT32_MAX); }
                else { editedSprite.SetTexture(spriteTextures[i]); }
                ReleaseUnusedImages();
            }
        }
        ImGui::EndCombo();
    }
    if (editedSprite.HasTexture()) {
        const auto& imageMetadata = textureManager_->GetMetadata(editedSprite.GetTextureIndex());
        ImGui::Text("元画像：%d x %d", int(imageMetadata.width), int(imageMetadata.height));
        if (ImGui::Button("元画像サイズに合わせる")) {
            editedSprite.SetSize({ float(imageMetadata.width), float(imageMetadata.height) });
        }
    } else {
        ImGui::Text("画像未指定：上の欄で画像を設定すると描画されます。");
    }
    Vector2 spritePosition = editedSprite.GetPosition();
    if (ImGui::DragFloat2("画像の位置", &spritePosition.x, 1.0f)) {
        editedSprite.SetPosition(spritePosition);
    }
    Vector2 spriteSize = editedSprite.GetSize();
    if (ImGui::DragFloat2("画像のサイズ", &spriteSize.x, 1.0f, 1.0f, 2048.0f)) {
        editedSprite.SetSize(spriteSize);
    }
    float spriteRotation = editedSprite.GetRotation();
    if (ImGui::SliderAngle("画像の回転", &spriteRotation)) {
        editedSprite.SetRotation(spriteRotation);
    }
    auto spriteColor = editedSprite.GetColor();
    if (ImGui::ColorEdit4("画像の色・透明度", spriteColor.data())) {
        editedSprite.SetColor(spriteColor);
    }
    Vector2 spriteAnchor = editedSprite.GetAnchorPoint();
    if (ImGui::SliderFloat2("画像の基準点", &spriteAnchor.x, 0.0f, 1.0f)) {
        editedSprite.SetAnchorPoint(spriteAnchor);
    }
    bool flipX = editedSprite.GetFlipX();
    if (ImGui::Checkbox("左右反転", &flipX)) { editedSprite.SetFlipX(flipX); }
    ImGui::SameLine();
    bool flipY = editedSprite.GetFlipY();
    if (ImGui::Checkbox("上下反転", &flipY)) { editedSprite.SetFlipY(flipY); }
    if (ImGui::Button("左上を基準にする")) { editedSprite.SetAnchorPoint({ 0.0f, 0.0f }); }
    ImGui::SameLine();
    if (ImGui::Button("中央を基準にする")) { editedSprite.SetAnchorPoint({ 0.5f, 0.5f }); }
    ImGui::SameLine();
    if (ImGui::Button("右下を基準にする")) { editedSprite.SetAnchorPoint({ 1.0f, 1.0f }); }
    ImGui::Text("反転と回転は基準点を中心に行います。");
    ImGui::Separator();
    ImGui::Text("テクスチャの切り出し（元画像のピクセル単位）");
    ImGui::BeginDisabled(!editedSprite.HasTexture());
    Vector2 cropLeftTop = editedSprite.GetTextureLeftTop();
    if (ImGui::DragFloat2("切り出し左上(px)", &cropLeftTop.x, 1.0f)) {
        editedSprite.SetTextureLeftTop(cropLeftTop);
    }
    Vector2 cropSize = editedSprite.GetTextureSize();
    if (ImGui::DragFloat2("切り出しサイズ(px)", &cropSize.x, 1.0f)) {
        editedSprite.SetTextureSize(cropSize);
    }
    if (ImGui::Button("画像全体を使う")) { editedSprite.ResetTextureRegion(); }
    ImGui::SameLine();
    if (ImGui::Button("切り出しサイズで表示")) { editedSprite.SetSize(editedSprite.GetTextureSize()); }
    ImGui::EndDisabled();
    ImGui::Text("切り出し範囲は元画像の内側に制限されます。");
    ImGui::Separator();
    ImGui::Text("詳細UV変形");
    Vector2 uvPosition = editedSprite.GetUVPosition();
    if (ImGui::DragFloat2("UVオフセット", &uvPosition.x, 0.01f)) {
        editedSprite.SetUVPosition(uvPosition);
    }
    Vector2 uvScale = editedSprite.GetUVScale();
    if (ImGui::DragFloat2("UV倍率", &uvScale.x, 0.01f)) {
        editedSprite.SetUVScale(uvScale);
    }
    float uvRotation = editedSprite.GetUVRotation();
    if (ImGui::SliderAngle("UV回転", &uvRotation)) {
        editedSprite.SetUVRotation(uvRotation);
    }
}

void GameScene::DrawCameraSettings(std::size_t index)
{
    const bool active = index == cameras_.GetActiveIndex() && !isDebugCameraActive_;
    ImGui::BeginDisabled(active);
    if (ImGui::Button(active ? "使用中" : "このカメラを使う")) {
        cameras_.SetActiveCamera(index);
        isDebugCameraActive_ = false;
    }
    ImGui::EndDisabled();
    auto& editableCamera = cameras_.GetCamera(index);
    Vector3 position = editableCamera.GetTranslate();
    if (ImGui::DragFloat3("位置##ViewCamera", &position.x, 0.1f)) { editableCamera.SetTranslate(position); }
    Vector3 rotation = editableCamera.GetRotate();
    if (ImGui::DragFloat3("回転（ラジアン）", &rotation.x, 0.01f)) { editableCamera.SetRotate(rotation); }
    float fovY = editableCamera.GetFovY();
    if (ImGui::SliderAngle("垂直視野角", &fovY, 10.0f, 120.0f, "%.0f deg", ImGuiSliderFlags_AlwaysClamp)) {
        editableCamera.SetFovY(fovY);
    }
    float aspect = editableCamera.GetAspectRatio();
    if (ImGui::DragFloat("アスペクト比", &aspect, 0.01f, 0.2f, 4.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
        editableCamera.SetAspectRatio(aspect);
    }
    float nearClip = editableCamera.GetNearClip();
    float farClip = editableCamera.GetFarClip();
    if (ImGui::DragFloat("ニアクリップ", &nearClip, 0.01f, 0.01f, farClip - 0.01f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
        editableCamera.SetNearClip(nearClip);
    }
    if (ImGui::DragFloat("ファークリップ", &farClip, 0.5f, nearClip + 0.01f, 1000.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp)) {
        editableCamera.SetFarClip(farClip);
    }

}

void GameScene::DrawDebugCameraSettings()
{
    ImGui::Checkbox("デバッグカメラを使う（F1）", &isDebugCameraActive_);
    ImGui::Text("移動：W/A/S/D、上下：E/Q");
    ImGui::Text("視点操作：マウス");
    {
        Vector3 debugCamPos = debugCamera_.GetTranslation();
        if (ImGui::DragFloat3("カメラ位置", &debugCamPos.x, 0.1f))
        {
            debugCamera_.SetTranslation(debugCamPos);
        }
    }
}

#endif
