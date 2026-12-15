#include "GameScene.h"

#ifdef USE_IMGUI
#include "Game.h"
#include "DirectXBase.h"
#include "StringUtility.h"
#include "WinApp.h"
#include <shellapi.h>
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <format>

namespace
{
// ImGui passes vertex colors straight to the sRGB render target. Convert the palette once.
ImVec4 Color(unsigned rgb)
{
    auto linear = [](unsigned channel) {
        const float value = float(channel & 255u) / 255.0f;
        return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
    };
    return {linear(rgb >> 16), linear(rgb >> 8), linear(rgb), 1.0f};
}

const auto accent = Color(0x78B6FF);
const auto blue = Color(0x2563CE);
const auto raised = Color(0x282E38);
const auto toolbar = Color(0x181C24);
const auto outline = ImGui::ColorConvertFloat4ToU32(accent);
const auto muted = ImGui::ColorConvertFloat4ToU32(Color(0xA6B2C6));
const auto matte = ImGui::ColorConvertFloat4ToU32(Color(0x101319));
ImFont* headingFont = nullptr;
constexpr ImGuiWindowFlags panelFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

void Heading(const char* title)
{
    ImGui::PushFont(headingFont, 18);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
}

void Panel(const char* id, float x, float y, float width, float height)
{
    ImGui::SetNextWindowPos({x, y});
    ImGui::SetNextWindowSize({width, height});
    ImGui::Begin(id, nullptr, panelFlags);
}

std::string SpriteName(const Sprite& sprite)
{
    const auto path = std::filesystem::path(StringUtility::ConvertString(sprite.GetTextureFilePath()));
    return path.empty() ? "画像なし" : StringUtility::ConvertString(path.filename().native());
}
}

void Game::InitializeEditorStyle()
{
    auto& io = ImGui::GetIO();
    std::array<wchar_t, MAX_PATH> windows{};
    const auto length = GetWindowsDirectoryW(windows.data(), static_cast<UINT>(windows.size()));
    headingFont = nullptr;
    if (length && length < windows.size()) {
        const auto folder = std::filesystem::path(windows.data()) / L"Fonts";
        auto load = [&](const wchar_t* name, float size) {
            ImFontConfig config;
            config.Flags |= ImFontFlags_NoLoadError;
            const auto file = StringUtility::ConvertString((folder / name).native());
            return io.Fonts->AddFontFromFileTTF(file.c_str(), size, &config);
        };
        if (auto* font = load(L"NotoSansJP-VF.ttf", 16)) { io.FontDefault = font; }
        headingFont = load(L"YuGothB.ttc", 18);
    }
    auto& style = ImGui::GetStyle();
    style.FontSizeBase = 16;
    style.WindowPadding = {14, 13};
    style.FramePadding = {8, 6};
    style.ItemSpacing = {8, 8};
    style.ItemInnerSpacing = {7, 5};
    style.FrameRounding = 5;
    style.GrabRounding = 4;
    style.PopupRounding = 7;
    style.ScrollbarSize = 10;
    style.ScrollbarRounding = 5;
    style.WindowBorderSize = 1;
    style.SeparatorTextPadding = {0, 6};
    auto* c = style.Colors;
    c[ImGuiCol_Text] = Color(0xEBEFF6);
    c[ImGuiCol_TextDisabled] = Color(0xA0AEC2);
    c[ImGuiCol_WindowBg] = Color(0x1C212A);
    c[ImGuiCol_PopupBg] = Color(0x222833);
    c[ImGuiCol_Border] = Color(0x343B48);
    c[ImGuiCol_Separator] = c[ImGuiCol_Border];
    c[ImGuiCol_FrameBg] = Color(0x10151D);
    c[ImGuiCol_FrameBgHovered] = Color(0x283952);
    c[ImGuiCol_FrameBgActive] = Color(0x193F70);
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = toolbar;
    c[ImGuiCol_Button] = Color(0x333D4D);
    c[ImGuiCol_ButtonHovered] = Color(0x415678);
    c[ImGuiCol_ButtonActive] = blue;
    c[ImGuiCol_Header] = raised;
    c[ImGuiCol_HeaderHovered] = Color(0x354458);
    c[ImGuiCol_HeaderActive] = Color(0x294E7F);
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = Color(0xB6D7FF);
    c[ImGuiCol_ScrollbarBg] = toolbar;
    c[ImGuiCol_ScrollbarGrab] = Color(0x465267);
    c[ImGuiCol_ScrollbarGrabHovered] = Color(0x637391);
    c[ImGuiCol_ScrollbarGrabActive] = accent;
    c[ImGuiCol_TextSelectedBg] = Color(0x255599);
}

void GameScene::BindSceneView()
{
    const auto& v = sceneView_;
    const D3D12_VIEWPORT viewport{v.x, v.y, v.width, v.height, 0, 1};
    const D3D12_RECT rect{LONG(v.x), LONG(v.y), LONG(std::ceil(v.x + v.width)), LONG(std::ceil(v.y + v.height))};
    auto* commands = directXBase_->GetCommandList().Get();
    commands->RSSetViewports(1, &viewport);
    commands->RSSetScissorRects(1, &rect);
}

void GameScene::DrawSettings()
{
    const auto& io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    if (w <= 0 || h <= 0) { return; }
    const float left = std::min(236.0f, w * 0.22f);
    const float right = std::min(364.0f, w * 0.32f);
    const bool compact = w < 1000;
    const float bar = compact ? 84.0f : 56.0f;
    const float space = w - left - right;
    const float scale = std::min((space - std::min(32.0f, space * 0.1f)) / WinApp::kClientWidth,
        std::max(1.0f, h - bar - 116.0f) / WinApp::kClientHeight);
    const float vw = WinApp::kClientWidth * scale, vh = WinApp::kClientHeight * scale;
    const float x = left + (space - vw) * 0.5f, y = (h + bar - vh) * 0.5f;
    // The back buffer stays at the game's logical size when the client window is resized.
    const float sx = WinApp::kClientWidth / w, sy = WinApp::kClientHeight / h;
    sceneView_ = preview_ ? SceneView{} : SceneView{x * sx, y * sy, vw * sx, vh * sy};
    ImportDroppedImages();
    if (focusSprites_) {
        selected_ = Item::Sprite;
        selectedIndex_ = sprites_.size() - 1;
    }
    if (preview_) {
        dragging_ = false;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { preview_ = false; }
        return;
    }
    if (selected_ == Item::Sprite && selectedIndex_ >= sprites_.size()) { selected_ = Item::Sprites; }

    auto* bg = ImGui::GetBackgroundDrawList();
    bg->AddRectFilled({0, 0}, {w, y}, matte);
    bg->AddRectFilled({0, y + vh}, {w, h}, matte);
    bg->AddRectFilled({0, y}, {x, y + vh}, matte);
    bg->AddRectFilled({x + vw, y}, {w, y + vh}, matte);
    bg->PushClipRect({left, bar}, {w - right, h}, true);
    bg->AddRectFilled({left, bar}, {w - right, bar + 44}, ImGui::ColorConvertFloat4ToU32(toolbar));
    bg->AddRectFilled({left + 16, bar + 42}, {left + 114, bar + 44}, outline);
    bg->AddText({left + 16, bar + 13}, IM_COL32_WHITE, "シーンビュー");
    if (space > 370) {
        bg->AddText({w - right - 130, bar + 13}, muted, "1280 x 720   16:9");
    }
    bg->AddRect({x - 1, y - 1}, {x + vw + 1, y + vh + 1}, ImGui::GetColorU32(ImGuiCol_Border));
    bg->AddText({left + 16, h - 32}, muted,
        isDebugCameraActive_ ? "ドラッグで視点を操作    F1 で解除" : "画像をドロップして追加    /    ドラッグで移動");
    if (!dropStatus_.empty() && h - y - vh > 76) {
        bg->AddText({left + 16, y + vh + 14}, outline, dropStatus_.c_str());
    }
    bg->PopClipRect();
    EditSpriteInView();

    ImGui::PushStyleColor(ImGuiCol_WindowBg, toolbar);
    Panel("##EditorToolbar", 0, 0, w, bar);
    ImGui::PopStyleColor();
    if (w > 760) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("GameScene");
        ImGui::SameLine(w * 0.5f - 75);
    } else {
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), w * 0.5f - 75));
    }
    ImGui::PushStyleColor(ImGuiCol_Button, blue);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.055f, 0.21f, 0.82f, 1));
    if (ImGui::Button("プレビュー   F5", {150, 29})) { preview_ = true; }
    ImGui::PopStyleColor(2);
    ImGui::SameLine(std::max(ImGui::GetItemRectMax().x + 8, w - 118));
    if (ImGui::Button("タイトルへ", {102, 29}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { ImGui::OpenPopup("タイトルに戻る"); }
    if (ImGui::BeginPopupModal("タイトルに戻る", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("シーンの編集内容と配置した画像はリセットされます。");
        if (ImGui::Button("戻る")) { ReturnToTitle(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("キャンセル")) { ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    if (compact) { ImGui::SetCursorPos({14, 48}); }
    else { ImGui::SameLine(w - 408); }
    auto usageLabel = [](const char* name, float value, const char* tooltip) {
        if (value < 0) { ImGui::TextDisabled("%s  —", name); }
        else { ImGui::TextColored(accent, "%s  %.1f%%", name, value); }
        ImGui::SetItemTooltip("%s", tooltip);
    };
    const float metricsX = ImGui::GetCursorPosX();
    usageLabel("CPU", usage_.Cpu(), "FKAlpha の CPU 使用率（全論理コアの合計を 100% として計測）");
    ImGui::SameLine(metricsX + 104);
    usageLabel("GPU", usage_.Gpu(), "FKAlpha が描画に使う GPU で最も稼働しているエンジンの使用率");
    ImGui::SameLine(metricsX + 208);
    ImGui::TextDisabled("%.0f FPS", io.Framerate);
    ImGui::End();

    Panel("##Hierarchy", 0, bar, left, h - bar);
    Heading("ヒエラルキー");
    DrawHierarchy();
    ImGui::End();

    Panel("##Inspector", w - right, bar, right, h - bar);
    Heading("インスペクター");
    ImGui::PushItemWidth(right * 0.44f);
    ImGui::PushID(static_cast<int>(selected_));
    ImGui::PushID(static_cast<int>(selectedIndex_));
    DrawInspector();
    ImGui::PopID();
    ImGui::PopID();
    ImGui::PopItemWidth();
    ImGui::End();
    focusSprites_ = false;
}

void GameScene::DrawHierarchy()
{
    auto row = [this](Item item, const char* label, size_t index = 0) {
        ImGui::PushID(static_cast<int>(item));
        ImGui::PushID(static_cast<int>(index));
        const bool active = selected_ == item && index == selectedIndex_;
        ImGui::Indent(15);
        ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        if (ImGui::Selectable(label, active)) {
            selected_ = item;
            selectedIndex_ = index;
        }
        ImGui::PopStyleColor();
        ImGui::Unindent(15);
        ImGui::PopID();
        ImGui::PopID();
    };
    constexpr auto open = ImGuiTreeNodeFlags_DefaultOpen;
    if (ImGui::CollapsingHeader("Blender", open)) {
        row(Item::Blender, "連携・再読み込み");
        for (size_t i = 0; i < blender_.meshes.size(); ++i) {
            row(Item::BlenderMesh, blender_.meshes[i].name.c_str(), i);
        }
    }
    if (ImGui::CollapsingHeader("3D オブジェクト", open)) {
        row(Item::Terrain, "地形");
        row(Item::Ball, "モンスターボール 1");
        row(Item::SecondBall, "モンスターボール 2");
        row(Item::Plane, "Plane");
        row(Item::Material, "3D 描画設定");
    }
    if (focusSprites_) { ImGui::SetNextItemOpen(true); }
    if (ImGui::CollapsingHeader("UI / スプライト", open)) {
        row(Item::Sprites, "追加・管理");
        for (size_t i = 0; i < sprites_.size(); ++i) {
            const auto name = std::format("{}  {}", i + 1, SpriteName(*sprites_[i]));
            row(Item::Sprite, name.c_str(), i);
            if (focusSprites_ && selectedIndex_ == i) { ImGui::SetScrollHereY(); }
        }
    }
    if (ImGui::CollapsingHeader("カメラ・照明", open)) {
        row(Item::Light, "ライティング");
        for (size_t i = 0; i < cameras_.GetCameraCount(); ++i) {
            const auto name = cameras_.GetName(i) + (!isDebugCameraActive_ && i == cameras_.GetActiveIndex() ? "  [使用中]" : "");
            row(Item::Camera, name.c_str(), i);
        }
        row(Item::DebugCamera, isDebugCameraActive_ ? "デバッグカメラ [使用中]" : "デバッグカメラ");
    }
    if (ImGui::CollapsingHeader("エフェクト")) {
        row(Item::Particles, "パーティクル共通");
        row(Item::ParticleGroup, "円形パーティクル", kCircleParticles);
        row(Item::ParticleGroup, "Plane パーティクル", kPlaneParticles);
        row(Item::Effect, "CosmicMist");
    }
    if (ImGui::CollapsingHeader("オーディオ")) {
        row(Item::Bgm, "BGM");
        row(Item::Sound, "効果音");
    }
}

void GameScene::DrawInspector()
{
    switch (selected_) {
    case Item::Blender: {
        ImGui::SeparatorText("Blender 連携");
        if (ImGui::Button("Blender を起動")) {
            const auto script = blenderFile_.parent_path() / "FKLink.py";
            const auto args = L"--python \"" + script.native() + L"\"";
            const auto result = ShellExecuteW(window_->GetHwnd(), L"open",
                LR"(C:\Program Files\Blender Foundation\Blender 5.1\blender.exe)",
                args.c_str(), nullptr, SW_SHOWNORMAL);
            blenderStatus_ = reinterpret_cast<INT_PTR>(result) <= 32 ?
                "Blender 5.1 を起動できませんでした。" : "Blender の FKEngine タブから送信してください。";
        }
        ImGui::TextWrapped("3D ビューでメッシュを選択し、N キー → FKEngine → 選択メッシュを送信。");
        ImGui::Checkbox("自動受信", &autoReceive_);
        ImGui::SameLine();
        if (ImGui::Button("再読み込み")) { ReceiveBlender(true); }
        ImGui::BeginDisabled(blender_.meshes.empty());
        ImGui::Checkbox("Blender モデルだけを表示", &soloBlender_);
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s", blenderStatus_.c_str());
        ImGui::TextWrapped("再送すると前回の受信内容と配置の編集を置き換えます。");
        break;
    }
    case Item::BlenderMesh: {
        auto& mesh = blender_.meshes.at(selectedIndex_);
        ImGui::TextWrapped("%s", mesh.name.c_str());
        ImGui::Checkbox("表示", &mesh.visible);
        ImGui::Checkbox("Blender モデルだけを表示", &soloBlender_);
        DrawTransform(mesh.transform);
        ImGui::SeparatorText("マテリアル");
        for (size_t i = 0; i < mesh.parts.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::ColorEdit4("ベースカラー", &mesh.parts[i]->model.GetMaterial().color.x);
            ImGui::PopID();
        }
        break;
    }
    case Item::Terrain: ImGui::TextUnformatted("地形"); DrawTransform(terrainObject_.GetTransform()); break;
    case Item::Ball: ImGui::TextUnformatted("モンスターボール 1"); DrawTransform(sphereObject_.GetTransform()); break;
    case Item::SecondBall:
        ImGui::TextUnformatted("モンスターボール 2");
        DrawSecondSphereSettings();
        DrawTransform(secondSphere_.GetTransform());
        break;
    case Item::Plane:
        ImGui::Checkbox("モンスターボール用テクスチャ", &useMonsterBall_);
        ImGui::TextWrapped("モンスターボール 1 と位置・回転・大きさを共有");
        DrawTransform(sphereObject_.GetTransform());
        break;
    case Item::Material: DrawModelSettings(); break;
    case Item::Sprites: DrawSpriteCollectionSettings(); break;
    case Item::Sprite:
        ImGui::TextWrapped("%s", SpriteName(*sprites_[selectedIndex_]).c_str());
        DrawSpriteSettings(selectedIndex_);
        break;
    case Item::Particles: DrawParticleSettings(); break;
    case Item::ParticleGroup: DrawParticleGroupSettings(selectedIndex_); break;
    case Item::Effect: DrawEffectSettings(); break;
    case Item::Camera: DrawCameraSettings(selectedIndex_); break;
    case Item::DebugCamera: DrawDebugCameraSettings(); break;
    case Item::Light: DrawLightingSettings(); break;
    case Item::Bgm: DrawSoundSettings(true); break;
    case Item::Sound: DrawSoundSettings(false); break;
    }
}

void GameScene::EditSpriteInView()
{
    const auto& io = ImGui::GetIO();
    const auto& v = sceneView_;
    const float sx = io.DisplaySize.x / WinApp::kClientWidth;
    const float sy = io.DisplaySize.y / WinApp::kClientHeight;
    const ImVec2 origin{v.x * sx, v.y * sy};
    const ImVec2 end{origin.x + v.width * sx, origin.y + v.height * sy};
    const float scale = v.width * sx / WinApp::kClientWidth;
    const Vector2 mouse{(io.MousePos.x - origin.x) / scale, (io.MousePos.y - origin.y) / scale};
    if (!ImGui::IsMouseDown(0) || isDebugCameraActive_ || !showSprites_) { dragging_ = false; }
    if (!showSprites_ || soloBlender_) { dragging_ = false; return; }
    if (!isDebugCameraActive_ && !io.WantCaptureMouse && ImGui::IsMouseClicked(0) &&
        ImGui::IsMouseHoveringRect(origin, end, false)) {
        // Test in reverse draw order, undoing rotation, flips and the anchor offset.
        for (size_t i = sprites_.size(); i-- > 0;) {
            const Sprite& sprite = *sprites_[i];
            const auto pos = sprite.GetPosition(), size = sprite.GetSize(), anchor = sprite.GetAnchorPoint();
            const float dx = mouse.x - pos.x, dy = mouse.y - pos.y;
            const float c = std::cos(sprite.GetRotation()), s = std::sin(sprite.GetRotation());
            const float u = (dx * c + dy * s) * (sprite.GetFlipX() ? -1 : 1) + anchor.x * size.x;
            const float t = (dy * c - dx * s) * (sprite.GetFlipY() ? -1 : 1) + anchor.y * size.y;
            if (u < 0 || t < 0 || u > size.x || t > size.y) { continue; }
            selected_ = Item::Sprite;
            selectedIndex_ = i;
            dragging_ = true;
            dragOffset_ = {dx, dy};
            break;
        }
    }
    if (selected_ != Item::Sprite || selectedIndex_ >= sprites_.size()) { return; }
    auto& sprite = *sprites_[selectedIndex_];
    if (dragging_ && ImGui::IsMousePosValid()) {
        sprite.SetPosition({mouse.x - dragOffset_.x, mouse.y - dragOffset_.y});
    }
    const auto pos = sprite.GetPosition(), size = sprite.GetSize(), anchor = sprite.GetAnchorPoint();
    const float c = std::cos(sprite.GetRotation()), s = std::sin(sprite.GetRotation());
    auto corner = [&](float u, float t) {
        const float dx = (u - anchor.x) * size.x * (sprite.GetFlipX() ? -1 : 1);
        const float dy = (t - anchor.y) * size.y * (sprite.GetFlipY() ? -1 : 1);
        return ImVec2{origin.x + (pos.x + c * dx - s * dy) * scale, origin.y + (pos.y + s * dx + c * dy) * scale};
    };
    const ImVec2 corners[] = {corner(0, 0), corner(1, 0), corner(1, 1), corner(0, 1)};
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->PushClipRect(origin, end, true);
    draw->AddPolyline(corners, 4, outline, 2.0f, ImDrawFlags_Closed);
    for (const auto& p : corners) { draw->AddCircleFilled(p, 3.0f, outline); }
    draw->PopClipRect();
}
#endif
