#pragma once
#include "Model.h"
#include "Object3DBase.h"
#include <filesystem>
#include <memory>

class BlenderScene
{
public:
    static constexpr size_t kMaxParts = 256;
    struct Part {
        Model model;
        Object3DBase object;
    };
    struct Mesh {
        std::string name;
        FKEngine::Transform transform;
        std::vector<std::unique_ptr<Part>> parts;
        bool visible = true;
    };
    // Replace the scene only after every part has been validated and uploaded.
    void Load(const std::filesystem::path& path, ModelBase& base, const ViewCamera& camera,
        std::vector<uint32_t>& acquiredTextures);
    std::vector<Mesh> meshes;
};
