#include "FPFramework.h"
#include "PlayScene.h"
#include <string_view>

enum class SceneId : std::uint32_t { Play };

class GameFactory final : public AbstractSceneFactory
{
public:
    std::unique_ptr<BaseScene> CreateScene(SceneId id) override
    {
        if (id == SceneId::Play) { return std::make_unique<PlayScene>(); }
        return nullptr;
    }
};

class MyGame final : public FPFramework
{
public:
    explicit MyGame(bool smokeTest) : smokeTest_(smokeTest) {}

private:
    const wchar_t* GetWindowTitle() const override { return L"MyGame"; }

    bool Initialize() override
    {
        std::filesystem::current_path(GetExecutableDirectory());
        if (!FPFramework::Initialize()) { return false; }
        clearColor_ = {0.04f, 0.08f, 0.16f, 1.0f};
        return StartScenes(std::make_unique<GameFactory>(), SceneId::Play, smokeTest_, {});
    }

    void OnFrameComplete() override
    {
        if (IsSceneSmokeTest() && sceneManager_.GetSceneFrame() >= 3) { RequestEnd(); }
    }

    bool smokeTest_;
};

int WINAPI WinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPSTR args, _In_ int)
{
    MyGame game(std::string_view(args) == "--smoke-test");
    return game.Run();
}
