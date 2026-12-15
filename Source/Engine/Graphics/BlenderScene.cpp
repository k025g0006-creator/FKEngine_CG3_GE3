#include "BlenderScene.h"
#include "ModelBase.h"
#include "StringUtility.h"
#include "TextureManager.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <fstream>

namespace
{
float Number(const nlohmann::json& value)
{
    const float number = value.get<float>();
    if (!std::isfinite(number)) { throw std::runtime_error("Invalid Blender number."); }
    return number;
}

std::string TexturePath(const std::filesystem::path& folder, const std::string& name)
{
    if (name.size() != 68 || name.find_first_not_of("0123456789abcdef") != 64 ||
        !(name.ends_with(".bmp") || name.ends_with(".jpg") || name.ends_with(".png"))) {
        throw std::runtime_error("Invalid Blender texture name.");
    }
    return StringUtility::ConvertString((folder / name).native());
}
}

void BlenderScene::Load(const std::filesystem::path& path, ModelBase& base, const ViewCamera& camera,
    std::vector<uint32_t>& acquiredTextures)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) { throw std::runtime_error("Cannot open scene.fkmesh"); }
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    char magic[4];
    uint32_t bytes = 0;
    stream.read(magic, sizeof(magic));
    stream.read(reinterpret_cast<char*>(&bytes), sizeof(bytes));
    if (std::string_view(magic, 4) != "FKM1" || bytes == 0 || bytes > 1024 * 1024) {
        throw std::runtime_error("Invalid FK mesh header.");
    }
    std::string header(bytes, '\0');
    stream.read(header.data(), bytes);
    const auto document = nlohmann::json::parse(header);
    const auto& objects = document.at("objects");
    if (document.at("version") != 1 || !objects.is_array() || objects.empty() || objects.size() > kMaxParts) {
        throw std::runtime_error("Unsupported or empty Blender scene.");
    }
    std::vector<Mesh> next;
    auto* textures = TextureManager::GetInstance();
    size_t remaining = (128 * 1024 * 1024) / sizeof(Model::VertexData);
    size_t partCount = 0;
    for (const auto& entry : objects) {
        auto& mesh = next.emplace_back();
        mesh.name = entry.at("name").get<std::string>();
        const auto& pos = entry.at("position");
        mesh.transform.translate = {Number(pos.at(0)), Number(pos.at(1)), Number(pos.at(2))};
        const auto& parts = entry.at("parts");
        if (!parts.is_array() || parts.empty()) { throw std::runtime_error("Missing Blender mesh parts."); }
        for (const auto& source : parts) {
            const auto count = source.at("vertices").get<size_t>();
            if (++partCount > kMaxParts || count == 0 || count > remaining || count % 3 != 0) {
                throw std::runtime_error("Invalid Blender triangle count.");
            }
            remaining -= count;
            Model::ModelData data;
            data.vertices.resize(count);
            stream.read(reinterpret_cast<char*>(data.vertices.data()), count * sizeof(Model::VertexData));
            for (const auto& v : data.vertices) {
                const auto& p = v.position;
                const auto& n = v.normal;
                if (p.w != 1 || !std::isfinite(p.x + p.y + p.z + n.x + n.y + n.z + v.texcoord.x + v.texcoord.y)) {
                    throw std::runtime_error("Invalid Blender vertex.");
                }
            }
            const auto& color = source.at("color");
            const Vector4 tint{Number(color.at(0)), Number(color.at(1)), Number(color.at(2)), Number(color.at(3))};
            data.material.textureFilePath = TexturePath(path.parent_path(), source.at("texture").get<std::string>());
            auto& part = *mesh.parts.emplace_back(std::make_unique<Part>());
            const auto previous = textures->GetTextureCount();
            part.model.Initialize(&base, std::move(data));
            if (textures->GetTextureCount() != previous) { acquiredTextures.push_back(part.model.GetTextureIndex()); }
            part.model.GetMaterial().color = tint;
            part.object.Initialize(base.GetDirectXBase(), &camera);
            part.object.SetModel(&part.model);
        }
    }
    if (stream.peek() != std::char_traits<char>::eof()) { throw std::runtime_error("Unexpected Blender data."); }
    meshes.swap(next);
}
