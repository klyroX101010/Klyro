#pragma once

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct StudioMeshAsset
{
    std::string assetType = "mesh";
    std::string assetId;
    std::string name;
    std::string sourceFormat;
    std::string mimeType = "application/vnd.klyro.mesh";
    std::string payloadEncoding = "zlib+base64";
    std::uint32_t sizeBytes = 0;
    std::uint32_t uncompressedSizeBytes = 0;
    std::string sha256;
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::string payload;
};

struct StudioTerrain
{
    static constexpr int Resolution = 33;
    static constexpr int CellResolution = Resolution - 1;
    static constexpr size_t HeightCount = Resolution * Resolution;
    static constexpr size_t PaintCount = CellResolution * CellResolution;

    bool enabled = false;
    std::array<float, HeightCount> heights{};
    std::array<std::uint8_t, PaintCount> paint{};
    bool waterEnabled = false;
    float waterLevel = 0.0f;
    bool operator==(const StudioTerrain&) const = default;
};

struct StudioPart
{
    std::string name;
    glm::vec3 position{0.0f};
    glm::vec3 size{1.0f};
    glm::vec3 rotation{0.0f};
    glm::vec3 color{0.25f, 0.62f, 0.9f};
    std::string kind = "Part";
    int damage = 0;
    std::string material = "Plastic";
    std::string texture = "None";
    std::string group{};
    std::string meshName{};
};

struct StudioPrefab
{
    std::string name;
    std::vector<StudioPart> parts;
};

#include "StudioFeatures.h"

struct StudioProject
{
    std::string name = "Untitled Studio Game";
    std::string description;
    std::string script;
    long long publishedGameId = 0;
    std::vector<StudioPart> parts;
    std::vector<StudioPrefab> prefabs;
    StudioTerrain terrain;
    std::vector<StudioMeshAsset> meshes;
    std::vector<StudioAnimation> animations;
    std::vector<StudioGuiElement> guiElements;
    nlohmann::json geometryExtensions = nlohmann::json::object();

    nlohmann::json ToJson() const;
    static bool FromJson(const nlohmann::json& data, StudioProject& project,
                         std::string& error);
};

bool IsStudioMaterial(const std::string& material);
bool IsStudioTexture(const std::string& texture);

StudioProject CreateDefaultStudioProject();
StudioProject CreateObbyTutorialProject();
StudioProject CreateRacingTemplateProject();
StudioProject CreateShowcaseTemplateProject();
bool SaveStudioProjectLocally(const StudioProject& project, std::string& error);
bool LoadStudioProjectLocally(const std::string& name, StudioProject& project,
                              std::string& error);
