#pragma once

#include "BaseScene.h"
#include "Sprite.h"
#include <optional>

class PlayScene final : public BaseScene
{
public:
    bool Initialize(const SceneContext& context) override;
    void UpdateInput(const Input& input, long, long, bool) override;
    void Update(float deltaTime) override;
    void Draw() override;
    void Finalize() override;

private:
    SpriteBase* spriteBase_ = nullptr;
    std::optional<Sprite> player_;
    Vector2 position_{};
    Vector2 direction_{};
    uint32_t textureIndex_ = UINT32_MAX;
};
