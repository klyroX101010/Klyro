#pragma once

#include "StudioProject.h"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

struct StudioMeshVertex
{
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    glm::vec2 uv{0.0f};
};

enum class StudioSolidOperation
{
    Union,
    Subtract,
    Intersect
};

enum class StudioTerrainBrush
{
    Raise,
    Lower,
    Paint
};

bool ValidateStudioTerrain(const StudioTerrain& terrain, std::string& error);
bool ValidateStudioMeshAsset(const StudioMeshAsset& asset, std::string& error);
bool EncodeStudioMesh(const std::string& name, const std::string& format,
                      const std::vector<StudioMeshVertex>& vertices,
                      const std::vector<std::uint32_t>& indices,
                      StudioMeshAsset& asset, std::string& error);
bool DecodeStudioMesh(const StudioMeshAsset& asset,
                      std::vector<StudioMeshVertex>& vertices,
                      std::vector<std::uint32_t>& indices, std::string& error);
bool ImportStudioMeshFile(const std::filesystem::path& path,
                          const std::string& name, StudioMeshAsset& asset,
                          StudioPart& part, std::string& error);
bool CreateStudioSolidResult(StudioSolidOperation operation,
                             const StudioPart& first, const StudioPart& second,
                             const std::string& name, StudioMeshAsset& asset,
                             StudioPart& part, std::string& error);

void ApplyStudioTerrainBrush(StudioTerrain& terrain, StudioTerrainBrush brush,
                             float worldX, float worldZ, float strength,
                             float radius, std::uint8_t paintIndex);
float SampleStudioTerrainHeight(const StudioTerrain& terrain,
                                float worldX, float worldZ);
void BuildStudioTerrainGeometry(
    const StudioTerrain& terrain,
    std::array<std::vector<StudioMeshVertex>, 5>& vertices,
    std::array<std::vector<std::uint32_t>, 5>& indices);
bool ImportStudioHeightMap(const std::filesystem::path& path,
                           StudioTerrain& terrain, std::string& error);
bool ExportStudioHeightMap(const std::filesystem::path& path,
                           const StudioTerrain& terrain, std::string& error);
