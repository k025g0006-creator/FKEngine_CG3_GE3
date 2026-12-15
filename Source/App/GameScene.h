#pragma once

#include "BlendMode.h"
#include "BlenderScene.h"
#include "DebugCamera.h"
#ifdef USE_IMGUI
#include "EditorUsage.h"
#endif
#include "BaseScene.h"
#include "MaltiCamera.h"
#include "Model.h"
#include "Object3DBase.h"
#include "ParticleSystem.h"
#include "Sprite.h"
#include "SpriteBase.h"
#include "Sound.h"
#ifdef FK_ENABLE_EFFEKSEER
#include "EffekseerSceneEffect.h"
#endif
#include <array>
#include <iosfwd>
#include <memory>
#include <vector>

class DirectXBase;
class Input;
class ModelManager;
class SRVInformationManager;
class TextureManager;

// FKAlphaのゲームプレイシーン。
class GameScene final : public BaseScene
{
public:
    bool Initialize(const SceneContext& context) override;
    void UpdateInput(const Input& input, long mouseX, long mouseY, bool isLeftMouseDown) override;
    void Update(float deltaTime) override;
    void Draw() override;
    void Finalize() override;
    void PrepareSmokeFrame(uint32_t frame, std::ostream& log) override;
    bool DidSmokeTestPass() const override;
#ifdef USE_IMGUI
    void DrawSettings() override;
#endif

private:
    void InitializeModels();
    void InitializeSprites();
    void ImportDroppedImages();
    void ReleaseUnusedImages();
    void ReceiveBlender(bool force);
    BlenderScene blender_;
    std::filesystem::path blenderFile_;
    std::filesystem::file_time_type blenderStamp_{};
    std::string blenderStatus_;
    float blenderTimer_ = 0;
    bool autoReceive_ = true;
    bool soloBlender_ = false;
    bool blenderTest_ = false;
    bool InitializeAudio(const SceneContext& context);
    HRESULT PlaySe();
    HRESULT UpdateSeSpatialization(const ViewCamera& camera);
    void ReturnToTitle();
    Sprite& CreateSprite(const std::string& texture, const Vector2& position, const Vector2& size);
    Sprite& DuplicateSprite(std::size_t index);
    void CheckModels(std::ostream& log);
    void CheckTextures(std::ostream& log);
    void CheckSprites(std::ostream& log);
    void CheckDebugCamera(std::ostream& log);
#ifdef USE_IMGUI
    enum class Item { Terrain, Ball, SecondBall, Plane, Material, Sprites, Sprite, Particles,
        ParticleGroup, Effect, Camera, DebugCamera, Light, Bgm, Sound, Blender, BlenderMesh };
    Item selected_ = Item::Terrain;
    std::size_t selectedIndex_ = 0;
    bool preview_ = false;
    EditorUsage usage_;
    bool usageTest_ = false;
    bool dragging_ = false;
    Vector2 dragOffset_{};
    struct SceneView {
        float x = 0, y = 0, width = 1280, height = 720;
    } sceneView_;
    void DrawHierarchy();
    void DrawInspector();
    void EditSpriteInView();
    void BindSceneView();
    void DrawTransform(FKEngine::Transform& transform);
    void DrawEffectSettings();
    void DrawParticleSettings();
    void DrawParticleGroupSettings(std::size_t groupIndex);
    void DrawModelSettings();
    void DrawSecondSphereSettings();
    void DrawLightingSettings();
    void DrawSpriteCollectionSettings();
    void DrawSpriteSettings(std::size_t index);
    void DrawCameraSettings(std::size_t index);
    void DrawDebugCameraSettings();
    void DrawSoundSettings(bool loop);
    void RefreshSoundFiles();
#endif

    DirectXBase* directXBase_ = nullptr;
    IXAudio2* audio_ = nullptr;
    std::ostream* log_ = nullptr;
    Sound alarm_;
    Sound bgm_;
    bool spatialSeEnabled_ = false;
    Sound::SpatialSeSettings spatialSeSettings_;
    HRESULT loadResult_ = S_OK;
    HRESULT bgmLoadResult_ = S_OK;
#ifdef USE_IMGUI
    std::filesystem::path soundDirectory_;
    std::vector<std::filesystem::path> soundFiles_;
    std::filesystem::path selectedSe_, selectedBgm_, loadedSe_, loadedBgm_;
    std::string seStatus_, bgmStatus_;
#endif
    TextureManager* textureManager_ = nullptr;
    ModelManager* modelManager_ = nullptr;
    Model* planeModel_ = nullptr;
    Model* terrainModel_ = nullptr;
    MaltiCamera cameras_;
    DebugCamera debugCamera_;
    bool isDebugCameraActive_ = false;
    Model sphereAppearance_;
    Object3DBase planeObject_;
    Object3DBase terrainObject_;
    Object3DBase sphereObject_;
    Object3DBase secondSphere_;
    int currentBlendMode_ = kBlendModeNone;
    float colorArray_[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    bool useMonsterBall_ = false;
    bool showBall_ = true;

    static constexpr std::size_t kMaxSpriteCount = 256;
    inline static const std::array<std::string, 5> spriteTextures{
        "Resources/uvChecker.png", "Resources/monsterBall.png", "Resources/circle.png",
        "Resources/grass.png", "Resources/fence.png"
    };
    SpriteBase* spriteBase_ = nullptr;
    WinApp* window_ = nullptr;
    std::vector<uint32_t> importedTextures_;
    std::string dropStatus_;
    bool focusSprites_ = false;
    std::vector<std::unique_ptr<Sprite>> sprites_;
    std::unique_ptr<Sprite> deferredSmokeSprite_;
    bool showSprites_ = true;
#ifdef USE_IMGUI
    int newSpriteTexture_ = 0;
    int spriteCreateCount_ = 1;
#endif

    enum ParticleGroupIndex : std::size_t { kCircleParticles, kPlaneParticles };
    ParticleSystem particleSystem_;
    SRVInformationManager* srvManager_ = nullptr;
    Object3DBase::ShadowSettings shadows_;
#ifdef FK_ENABLE_EFFEKSEER
    EffekseerSceneEffect cosmicMist_;
    Vector3 cosmicMistPosition_{0.0f, 0.5f, 0.0f};
#endif
    bool useInstancing_ = true;
    uint32_t retiredTextureSrvForSmoke_ = UINT32_MAX;
};
