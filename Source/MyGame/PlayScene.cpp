#include "PlayScene.h"
#include "Input.h"
#include "SpriteBase.h"
#include "StringUtility.h"
#include "TextureManager.h"
#include <algorithm>
#include <cmath>

namespace
{
constexpr float kRadius = 32.0f;
constexpr float kSpeed = 320.0f;
}

bool PlayScene::Initialize(const SceneContext& context)
{
    spriteBase_ = &context.spriteBase;
    const auto path = StringUtility::ConvertString((context.resourceDirectory / "Player.png").native());
    auto* textures = TextureManager::GetInstance();
    textures->LoadTexture(path);
    textureIndex_ = textures->GetTextureIndexByFilePath(path);
    player_.emplace();
    player_->Initialize(spriteBase_, textureIndex_);
    player_->SetAnchorPoint({0.5f, 0.5f});
    player_->SetSize({2 * kRadius, 2 * kRadius});
    position_ = {spriteBase_->GetScreenWidth() * 0.5f, spriteBase_->GetScreenHeight() * 0.5f};
    return true;
}

void PlayScene::UpdateInput(const Input& input, long, long, bool)
{
    direction_.x = float(input.PushKey(DIK_RIGHT) - input.PushKey(DIK_LEFT));
    direction_.y = float(input.PushKey(DIK_DOWN) - input.PushKey(DIK_UP));
}

void PlayScene::Update(float deltaTime)
{
    const float length = std::hypot(direction_.x, direction_.y);
    const float step = kSpeed * deltaTime / (length > 0 ? length : 1.0f);
    position_.x = std::clamp(position_.x + direction_.x * step, kRadius, spriteBase_->GetScreenWidth() - kRadius);
    position_.y = std::clamp(position_.y + direction_.y * step, kRadius, spriteBase_->GetScreenHeight() - kRadius);
    player_->SetPosition(position_);
    player_->Update();
}

void PlayScene::Draw()
{
    spriteBase_->SetCommonRenderState();
    player_->Draw();
}

void PlayScene::Finalize()
{
    player_.reset();
    if (textureIndex_ != UINT32_MAX)
    {
        TextureManager::GetInstance()->UnloadTexture(textureIndex_);
        textureIndex_ = UINT32_MAX;
    }
}
