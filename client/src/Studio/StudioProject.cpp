#include "StudioProject.h"
#include "StudioGeometry.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>

namespace {

constexpr size_t MaxParts = 256;
constexpr size_t MaxPrefabs = 24;
constexpr size_t MaxPrefabParts = 64;
constexpr size_t MaxMeshes = 64;
constexpr size_t MaxScriptLength = 16384;
constexpr size_t MaxProjectFileLength = 32 * 1024 * 1024;
constexpr size_t MaxProjectMeshPayloadBytes = 16 * 1024 * 1024;

bool ValidText(const std::string& value, size_t maxLength, bool allowEmpty)
{
    if (value.size() > maxLength || (!allowEmpty && value.empty()))
        return false;
    for (unsigned char character : value)
    {
        if (character < 0x20 && character != '\t' && character != '\n' &&
            character != '\r')
            return false;
        if (character == 0x7f)
            return false;
    }
    return true;
}

bool ValidSingleLineText(const std::string& value, size_t maxLength,
                         bool allowEmpty)
{
    if (!ValidText(value, maxLength, allowEmpty))
        return false;
    for (unsigned char character : value)
    {
        if (character < 0x20 || character == 0x7f)
            return false;
    }
    return true;
}

bool ValidVector(const glm::vec3& value, float minimum, float maximum)
{
    return std::isfinite(value.x) && std::isfinite(value.y) &&
           std::isfinite(value.z) && value.x >= minimum && value.x <= maximum &&
           value.y >= minimum && value.y <= maximum &&
           value.z >= minimum && value.z <= maximum;
}

bool ReadVector(const nlohmann::json& data, const char* key, glm::vec3& result)
{
    const auto found = data.find(key);
    if (found == data.end() || !found->is_array() || found->size() != 3)
        return false;
    for (size_t i = 0; i < 3; ++i)
    {
        if (!(*found)[i].is_number())
            return false;
        const double value = (*found)[i].get<double>();
        if (!std::isfinite(value) ||
            value < static_cast<double>(std::numeric_limits<float>::lowest()) ||
            value > static_cast<double>(std::numeric_limits<float>::max()))
            return false;
        result[static_cast<glm::length_t>(i)] = static_cast<float>(value);
    }
    return true;
}

bool ReadNonnegativeInteger(const nlohmann::json& value, std::uint64_t& result)
{
    if (value.is_number_unsigned())
    {
        result = value.get<std::uint64_t>();
        return true;
    }
    if (!value.is_number_integer())
        return false;
    const long long signedValue = value.get<long long>();
    if (signedValue < 0)
        return false;
    result = static_cast<std::uint64_t>(signedValue);
    return true;
}

std::filesystem::path ProjectsDirectory(std::string& error)
{
    const char* home = std::getenv(
#ifdef _WIN32
        "USERPROFILE"
#else
        "HOME"
#endif
    );
    if (!home || *home == '\0')
    {
        error = "Could not locate the user home directory";
        return {};
    }
    return std::filesystem::path(home) / "Documents" / "KlyroStudio";
}

std::string ProjectFileStem(const std::string& name)
{
    std::string stem;
    stem.reserve(name.size());
    for (unsigned char character : name)
    {
        if ((character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') ||
            character == '-' || character == '_')
        {
            stem.push_back(static_cast<char>(character));
        }
        else if (character == ' ' && !stem.empty() && stem.back() != '_')
        {
            stem.push_back('_');
        }
    }
    while (!stem.empty() && stem.back() == '_')
        stem.pop_back();
    return stem;
}

bool ProjectPath(const std::string& name, std::filesystem::path& path,
                 std::string& error)
{
    if (!ValidText(name, 80, false))
    {
        error = "Project name must be between 1 and 80 characters";
        return false;
    }
    const std::string stem = ProjectFileStem(name);
    if (stem.empty())
    {
        error = "Project name must contain a letter or number";
        return false;
    }
    const std::filesystem::path directory = ProjectsDirectory(error);
    if (directory.empty())
        return false;
    path = directory / (stem + ".klyro.json");
    return true;
}

bool ValidPart(const StudioPart& part)
{
    return ValidSingleLineText(part.name, 48, false) &&
           ValidVector(part.position, -10000.0f, 10000.0f) &&
           ValidVector(part.size, 0.05f, 1000.0f) &&
           ValidVector(part.rotation, -36000.0f, 36000.0f) &&
           ValidVector(part.color, 0.0f, 1.0f) &&
           (part.kind == "Part" || part.kind == "Spawn" || part.kind == "Hazard") &&
           part.damage >= 0 && part.damage <= 100 &&
           !(part.kind == "Hazard" && part.damage == 0) &&
           IsStudioMaterial(part.material) && IsStudioTexture(part.texture) &&
           ValidSingleLineText(part.group, 48, true) &&
           ValidSingleLineText(part.meshName, 48, true);
           ValidSingleLineText(part.meshName, 48, true);
}

bool MeshExists(const StudioProject& project, const std::string& name)
{
    return std::any_of(project.meshes.begin(), project.meshes.end(),
        [&](const StudioMeshAsset& mesh) { return mesh.name == name; });
}

bool ParsePart(const nlohmann::json& item, StudioPart& part, std::string& error)
{
    if (!item.is_object() || !item.contains("name") || !item["name"].is_string())
    {
        error = "Project contains an invalid scene part";
        return false;
    }
    part = StudioPart{};
    part.name = item["name"].get<std::string>();
    if (item.contains("kind"))
    {
        if (!item["kind"].is_string())
        {
            error = "Project scene part kind must be text";
            return false;
        }
        part.kind = item["kind"].get<std::string>();
    }
    if (item.contains("damage"))
    {
        std::uint64_t damage = 0;
        if (!ReadNonnegativeInteger(item["damage"], damage) || damage > 100)
        {
            error = "Project scene part damage is out of range";
            return false;
        }
        part.damage = static_cast<int>(damage);
    }
    if (item.contains("material"))
    {
        if (!item["material"].is_string())
        {
            error = "Project scene part material must be text";
            return false;
        }
        part.material = item["material"].get<std::string>();
    }
    if (item.contains("texture"))
    {
        if (!item["texture"].is_string())
        {
            error = "Project scene part texture must be text";
            return false;
        }
        part.texture = item["texture"].get<std::string>();
    }
    if (item.contains("group"))
    {
        if (!item["group"].is_string())
        {
            error = "Project scene part group must be text";
            return false;
        }
        part.group = item["group"].get<std::string>();
    }
    if (item.contains("meshName"))
    {
        if (!item["meshName"].is_string())
        {
            error = "Project scene part mesh name must be text";
            return false;
        }
        part.meshName = item["meshName"].get<std::string>();
    }
    if (!ReadVector(item, "position", part.position) ||
        !ReadVector(item, "size", part.size) ||
        !ReadVector(item, "rotation", part.rotation) ||
        !ReadVector(item, "color", part.color))
    {
        error = "Project contains a scene part with invalid transforms or color";
        return false;
    }
    if (!ValidPart(part))
    {
        error = "A scene part has invalid values";
        return false;
    }
    return true;
}

bool ValidateProject(const StudioProject& project, std::string& error)
{
    if (!ValidSingleLineText(project.name, 80, false) ||
        !ValidText(project.description, 2000, true) ||
        !ValidText(project.script, MaxScriptLength, true) ||
        project.publishedGameId < 0 || project.parts.size() > MaxParts ||
        project.prefabs.size() > MaxPrefabs || project.meshes.size() > MaxMeshes)
    {
        error = "Project fields are invalid or exceed their size limits";
        return false;
    }

    if (!ValidateStudioTerrain(project.terrain, error))
        return false;
    size_t totalCompressedMeshBytes = 0;
    size_t totalUncompressedMeshBytes = 0;
    for (size_t i = 0; i < project.meshes.size(); ++i)
    {
        const StudioMeshAsset& asset = project.meshes[i];
        if (!ValidateStudioMeshAsset(asset, error))
            return false;
        totalCompressedMeshBytes += asset.sizeBytes;
        totalUncompressedMeshBytes += asset.uncompressedSizeBytes;
        if (totalCompressedMeshBytes > MaxProjectMeshPayloadBytes ||
            totalUncompressedMeshBytes > MaxProjectMeshPayloadBytes)
        {
            error = "Project mesh payloads exceed the 16 MiB total limit";
            return false;
        }
        for (size_t previous = 0; previous < i; ++previous)
        {
            if (project.meshes[previous].name == asset.name ||
                (!asset.assetId.empty() &&
                 project.meshes[previous].assetId == asset.assetId))
            {
                error = "Mesh names and non-empty asset IDs must be unique";
                return false;
            }
        }
    }
    auto validMeshReference = [&](const StudioPart& part)
    {
        if (part.meshName.empty())
            return true;
        return std::any_of(project.meshes.begin(), project.meshes.end(),
            [&](const StudioMeshAsset& asset) { return asset.name == part.meshName; });
    };
    if (!ValidateStudioFeatures(project.animations, project.guiElements,
                                project.parts, project.script, error))
        return false;
    if (!project.geometryExtensions.is_object())
    {
        error = "Project geometry extensions must be an object";
        return false;
    }
    for (const char* key : {"terrain", "meshes"})
    {
        const auto found = project.geometryExtensions.find(key);
        if (found != project.geometryExtensions.end() &&
            (!found->is_structured() ||
             found->dump().size() > MaxProjectFileLength))
        {
            error = std::string("Project geometry extension '") + key +
                    "' is invalid or too large";
            return false;
        }
        if (found != project.geometryExtensions.end() &&
            std::string(key) == "meshes" && !found->is_array())
        {
            error = "Project mesh assets must be a list";
            return false;
        }
    }
    for (size_t i = 0; i < project.parts.size(); ++i)
    {
        const StudioPart& part = project.parts[i];
        if (!ValidPart(part) || !validMeshReference(part))
        {
            error = "A scene part has invalid values or references a missing mesh";
            return false;
        }
        if (!part.meshName.empty() && !MeshExists(project, part.meshName))
        {
            error = "A scene part references a missing mesh asset";
            return false;
        }
        for (size_t previous = 0; previous < i; ++previous)
        {
            if (project.parts[previous].name == part.name)
            {
                error = "Scene part names must be unique";
                return false;
            }
        }
    }
    for (size_t i = 0; i < project.prefabs.size(); ++i)
    {
        const StudioPrefab& prefab = project.prefabs[i];
        if (!ValidSingleLineText(prefab.name, 48, false) ||
            prefab.parts.empty() || prefab.parts.size() > MaxPrefabParts)
        {
            error = "A prefab has invalid values or too many parts";
            return false;
        }
        for (size_t previous = 0; previous < i; ++previous)
        {
            if (project.prefabs[previous].name == prefab.name)
            {
                error = "Prefab names must be unique";
                return false;
            }
        }
        for (size_t partIndex = 0; partIndex < prefab.parts.size(); ++partIndex)
        {
            const StudioPart& part = prefab.parts[partIndex];
            if (!ValidPart(part) || !validMeshReference(part))
            {
                error = "A prefab part has invalid values or references a missing mesh";
                return false;
            }
            if (!part.meshName.empty() && !MeshExists(project, part.meshName))
            {
                error = "A prefab part references a missing mesh asset";
                return false;
            }
            for (size_t previous = 0; previous < partIndex; ++previous)
            {
                if (prefab.parts[previous].name == part.name)
                {
                    error = "Prefab part names must be unique";
                    return false;
                }
            }
        }
    }
    if (project.ToJson().dump(2).size() > MaxProjectFileLength)
    {
        error = "Project document exceeds the maximum supported size";
        return false;
    }
    return true;
}

}

bool IsStudioMaterial(const std::string& material)
{
    return material == "Plastic" || material == "Metal" ||
           material == "Neon" || material == "Rubber" ||
           material == "Wood" || material == "Stone";
}

bool IsStudioTexture(const std::string& texture)
{
    return texture == "None" || texture == "Checker" ||
           texture == "Stripes" || texture == "Bricks" ||
           texture == "Tiles" || texture == "Wood";
}

namespace {

nlohmann::json PartToJson(const StudioPart& part)
{
    return {
        {"name", part.name},
        {"position", {part.position.x, part.position.y, part.position.z}},
        {"size", {part.size.x, part.size.y, part.size.z}},
        {"rotation", {part.rotation.x, part.rotation.y, part.rotation.z}},
        {"color", {part.color.x, part.color.y, part.color.z}},
        {"kind", part.kind},
        {"damage", part.damage},
        {"material", part.material},
        {"texture", part.texture},
        {"group", part.group},
        {"meshName", part.meshName},
    };
}

nlohmann::json PartsToJson(const std::vector<StudioPart>& parts)
{
    nlohmann::json serialized = nlohmann::json::array();
    for (const StudioPart& part : parts)
        serialized.push_back(PartToJson(part));
    return serialized;
}

}

nlohmann::json StudioProject::ToJson() const
{
    nlohmann::json serializedPrefabs = nlohmann::json::array();
    for (const StudioPrefab& prefab : prefabs)
    {
        serializedPrefabs.push_back({
            {"name", prefab.name},
            {"parts", PartsToJson(prefab.parts)},
        });
    }

    nlohmann::json serializedHeights = nlohmann::json::array();
    for (float height : terrain.heights)
        serializedHeights.push_back(height);
    nlohmann::json serializedPaint = nlohmann::json::array();
    for (std::uint8_t paint : terrain.paint)
        serializedPaint.push_back(paint);
    nlohmann::json serializedMeshes = nlohmann::json::array();
    for (const StudioMeshAsset& asset : meshes)
    {
        serializedMeshes.push_back({
            {"assetType", asset.assetType},
            {"assetId", asset.assetId},
            {"name", asset.name},
            {"sourceFormat", asset.sourceFormat},
            {"mimeType", asset.mimeType},
            {"sizeBytes", asset.sizeBytes},
            {"sha256", asset.sha256},
            {"metadata", {
                {"payloadEncoding", asset.payloadEncoding},
                {"uncompressedSizeBytes", asset.uncompressedSizeBytes},
                {"vertexCount", asset.vertexCount},
                {"indexCount", asset.indexCount},
            }},
            {"payload", asset.payload},
        });
    }

    nlohmann::json serialized = {
        {"version", 1},
        {"name", name},
        {"description", description},
        {"script", script},
        {"parts", PartsToJson(parts)},
        {"prefabs", std::move(serializedPrefabs)},
        {"terrain", {
            {"enabled", terrain.enabled},
            {"heights", std::move(serializedHeights)},
            {"paint", std::move(serializedPaint)},
            {"waterEnabled", terrain.waterEnabled},
            {"waterLevel", terrain.waterLevel},
        }},
        {"meshes", std::move(serializedMeshes)},
        {"animations", StudioAnimationsToJson(animations)},
        {"guiElements", StudioGuiElementsToJson(guiElements)},
    };
    if (geometryExtensions.is_object())
    {
        for (const char* key : {"terrain", "meshes"})
        {
            const auto found = geometryExtensions.find(key);
            if (found != geometryExtensions.end())
                serialized[key] = *found;
        }
    }
    return serialized;
}

bool StudioProject::FromJson(const nlohmann::json& data, StudioProject& project,
                             std::string& error)
{
    if (!data.is_object() || !data.contains("version") ||
        !data["version"].is_number_integer() || data["version"] != 1 ||
        !data.contains("name") || !data["name"].is_string() ||
        !data.contains("parts") || !data["parts"].is_array() ||
        !data.contains("script") || !data["script"].is_string())
    {
        error = "Project document is missing required fields or uses an unsupported version";
        return false;
    }

    StudioProject parsed;
    parsed.name = data["name"].get<std::string>();
    if (data.contains("description"))
    {
        if (!data["description"].is_string())
        {
            error = "Project description must be text";
            return false;
        }
        parsed.description = data["description"].get<std::string>();
    }
    parsed.script = data["script"].get<std::string>();
    if (data.contains("terrain"))
    {
        const nlohmann::json& terrainData = data["terrain"];
        if (!terrainData.is_object() ||
            !terrainData.contains("enabled") ||
            !terrainData["enabled"].is_boolean() ||
            !terrainData.contains("heights") ||
            !terrainData["heights"].is_array() ||
            terrainData["heights"].size() != StudioTerrain::HeightCount ||
            !terrainData.contains("paint") ||
            !terrainData["paint"].is_array() ||
            terrainData["paint"].size() != StudioTerrain::PaintCount ||
            !terrainData.contains("waterEnabled") ||
            !terrainData["waterEnabled"].is_boolean() ||
            !terrainData.contains("waterLevel") ||
            !terrainData["waterLevel"].is_number())
        {
            error = "Project terrain has invalid or missing fields";
            return false;
        }
        parsed.terrain.enabled = terrainData["enabled"].get<bool>();
        parsed.terrain.waterEnabled = terrainData["waterEnabled"].get<bool>();
        const double waterLevel = terrainData["waterLevel"].get<double>();
        if (!std::isfinite(waterLevel) ||
            waterLevel < static_cast<double>(std::numeric_limits<float>::lowest()) ||
            waterLevel > static_cast<double>(std::numeric_limits<float>::max()))
        {
            error = "Project terrain water level is invalid";
            return false;
        }
        parsed.terrain.waterLevel = static_cast<float>(waterLevel);
        for (size_t i = 0; i < StudioTerrain::HeightCount; ++i)
        {
            if (!terrainData["heights"][i].is_number())
            {
                error = "Project terrain height samples must be numbers";
                return false;
            }
            const double height = terrainData["heights"][i].get<double>();
            if (!std::isfinite(height) ||
                height < static_cast<double>(std::numeric_limits<float>::lowest()) ||
                height > static_cast<double>(std::numeric_limits<float>::max()))
            {
                error = "Project terrain contains an invalid height sample";
                return false;
            }
            parsed.terrain.heights[i] = static_cast<float>(height);
        }
        for (size_t i = 0; i < StudioTerrain::PaintCount; ++i)
        {
            std::uint64_t paint = 0;
            if (!ReadNonnegativeInteger(terrainData["paint"][i], paint) ||
                paint > 255)
            {
                error = "Project terrain paint sample is outside the supported range";
                return false;
            }
            parsed.terrain.paint[i] = static_cast<std::uint8_t>(paint);
        }
    }
    if (data.contains("meshes"))
    {
        if (!data["meshes"].is_array() || data["meshes"].size() > MaxMeshes)
        {
            error = "Project meshes must be a list of at most 64 assets";
            return false;
        }
        for (const nlohmann::json& item : data["meshes"])
        {
            if (!item.is_object() ||
                !item.contains("assetType") || !item["assetType"].is_string() ||
                !item.contains("assetId") || !item["assetId"].is_string() ||
                !item.contains("name") || !item["name"].is_string() ||
                !item.contains("sourceFormat") || !item["sourceFormat"].is_string() ||
                !item.contains("mimeType") || !item["mimeType"].is_string() ||
                !item.contains("sizeBytes") ||
                !item.contains("sha256") || !item["sha256"].is_string() ||
                !item.contains("metadata") || !item["metadata"].is_object() ||
                !item.contains("payload") || !item["payload"].is_string())
            {
                error = "Project contains an invalid mesh asset";
                return false;
            }
            const nlohmann::json& metadata = item["metadata"];
            if (!metadata.contains("payloadEncoding") ||
                !metadata["payloadEncoding"].is_string() ||
                !metadata.contains("uncompressedSizeBytes") ||
                !metadata.contains("vertexCount") ||
                !metadata.contains("indexCount"))
            {
                error = "Project mesh metadata is incomplete";
                return false;
            }
            StudioMeshAsset asset;
            asset.assetType = item["assetType"].get<std::string>();
            asset.assetId = item["assetId"].get<std::string>();
            asset.name = item["name"].get<std::string>();
            asset.sourceFormat = item["sourceFormat"].get<std::string>();
            asset.mimeType = item["mimeType"].get<std::string>();
            asset.payloadEncoding = metadata["payloadEncoding"].get<std::string>();
            std::uint64_t sizeBytes = 0;
            std::uint64_t uncompressedSizeBytes = 0;
            std::uint64_t vertexCount = 0;
            std::uint64_t indexCount = 0;
            if (!ReadNonnegativeInteger(item["sizeBytes"], sizeBytes) ||
                !ReadNonnegativeInteger(metadata["uncompressedSizeBytes"],
                                        uncompressedSizeBytes) ||
                !ReadNonnegativeInteger(metadata["vertexCount"], vertexCount) ||
                !ReadNonnegativeInteger(metadata["indexCount"], indexCount))
            {
                error = "Project mesh asset counts must be nonnegative integers";
                return false;
            }
            if (sizeBytes > std::numeric_limits<std::uint32_t>::max() ||
                uncompressedSizeBytes > std::numeric_limits<std::uint32_t>::max() ||
                vertexCount > std::numeric_limits<std::uint32_t>::max() ||
                indexCount > std::numeric_limits<std::uint32_t>::max())
            {
                error = "Project mesh asset counts exceed the supported range";
                return false;
            }
            asset.sizeBytes = static_cast<std::uint32_t>(sizeBytes);
            asset.uncompressedSizeBytes =
                static_cast<std::uint32_t>(uncompressedSizeBytes);
            asset.vertexCount = static_cast<std::uint32_t>(vertexCount);
            asset.indexCount = static_cast<std::uint32_t>(indexCount);
            asset.sha256 = item["sha256"].get<std::string>();
            asset.payload = item["payload"].get<std::string>();
            parsed.meshes.push_back(std::move(asset));
        }
    }
    if (data["parts"].size() > MaxParts)
    {
        error = "Project contains too many scene parts";
        return false;
    }

    for (const nlohmann::json& item : data["parts"])
    {
        StudioPart part;
        if (!ParsePart(item, part, error))
            return false;
        parsed.parts.push_back(std::move(part));
    }

    if (data.contains("prefabs"))
    {
        if (!data["prefabs"].is_array() || data["prefabs"].size() > MaxPrefabs)
        {
            error = "Project prefabs must be a valid list";
            return false;
        }
        for (const nlohmann::json& item : data["prefabs"])
        {
            if (!item.is_object() || !item.contains("name") ||
                !item["name"].is_string() || !item.contains("parts") ||
                !item["parts"].is_array() || item["parts"].empty() ||
                item["parts"].size() > MaxPrefabParts)
            {
                error = "Project contains an invalid prefab";
                return false;
            }
            StudioPrefab prefab;
            prefab.name = item["name"].get<std::string>();
            for (const nlohmann::json& partItem : item["parts"])
            {
                StudioPart part;
                if (!ParsePart(partItem, part, error))
                {
                    error = "Project prefab: " + error;
                    return false;
                }
                prefab.parts.push_back(std::move(part));
            }
            parsed.prefabs.push_back(std::move(prefab));
        }
    }

    if (data.contains("animations") &&
        !ParseStudioAnimations(data["animations"], parsed.animations, error))
        return false;
    if (data.contains("guiElements") &&
        !ParseStudioGuiElements(data["guiElements"], parsed.guiElements, error))
        return false;
    for (const char* key : {"terrain", "meshes"})
    {
        if (data.contains(key))
            parsed.geometryExtensions[key] = data[key];
    }

    if (!ValidateProject(parsed, error))
        return false;
    project = std::move(parsed);
    return true;
}

StudioProject CreateDefaultStudioProject()
{
    StudioProject project;
    project.parts.push_back({
        "SpawnPlatform", {0.0f, -0.5f, 0.0f}, {8.0f, 1.0f, 8.0f},
        glm::vec3(0.0f), {0.25f, 0.62f, 0.9f},
    });
    project.parts.push_back({
        "Part", {3.0f, 0.5f, 0.0f}, {2.0f, 2.0f, 2.0f},
        glm::vec3(0.0f), {0.9f, 0.48f, 0.22f},
    });
    project.script =
        "-- KlyroScript runs safely when you press Play or Run.\n"
        "print(\"Welcome to Klyro Studio\")\n"
        "-- Try: move(\"Part\", 3, 1, 0)\n";
    return project;
}

StudioProject CreateObbyTutorialProject()
{
    StudioProject project;
    project.name = "Obby Tutorial";
    project.description = "A guided obstacle course starter.";
    project.parts.push_back({
        "Spawn", {0.0f, 0.0f, 0.0f}, {8.0f, 1.0f, 8.0f},
        glm::vec3(0.0f), {0.20f, 0.78f, 0.38f}, "Spawn", 0,
    });
    project.parts.push_back({
        "Checkpoint1", {10.0f, 1.0f, 0.0f}, {5.0f, 1.0f, 5.0f},
        glm::vec3(0.0f), {0.25f, 0.62f, 0.90f},
    });
    project.parts.push_back({
        "DangerStep", {17.0f, 1.0f, 0.0f}, {4.0f, 1.0f, 4.0f},
        glm::vec3(0.0f), {0.90f, 0.18f, 0.15f}, "Hazard", 25,
    });
    project.parts.push_back({
        "Finish", {24.0f, 1.0f, 0.0f}, {8.0f, 1.0f, 8.0f},
        glm::vec3(0.0f), {1.0f, 0.80f, 0.20f},
    });
    project.script =
        "-- Obby tutorial\n"
        "print(\"Reach the finish!\")\n"
        "onTouch(\"DangerStep\", \"hurt\")\n"
        "function(\"hurt\")\n"
        "print(\"Watch out for hazards\")\n"
        "end()\n";
    return project;
}

StudioProject CreateRacingTemplateProject()
{
    StudioProject project;
    project.name = "Racing Template";
    project.description = "A straight track for a racing experience.";
    project.parts.push_back({
        "Start", {0.0f, 0.0f, 0.0f}, {12.0f, 1.0f, 12.0f},
        glm::vec3(0.0f), {0.20f, 0.78f, 0.38f}, "Spawn", 0,
    });
    project.parts.push_back({
        "Track", {0.0f, -0.5f, 20.0f}, {12.0f, 1.0f, 52.0f},
        glm::vec3(0.0f), {0.24f, 0.28f, 0.34f},
    });
    project.parts.push_back({
        "Finish", {0.0f, 0.0f, 46.0f}, {12.0f, 1.0f, 8.0f},
        glm::vec3(0.0f), {1.0f, 0.80f, 0.20f},
    });
    project.script =
        "-- Racing template\n"
        "print(\"Race to the finish\")\n";
    return project;
}

StudioProject CreateShowcaseTemplateProject()
{
    StudioProject project;
    project.name = "Showcase Template";
    project.description = "A colorful social hangout template.";
    project.parts.push_back({
        "Spawn", {0.0f, 0.0f, 0.0f}, {16.0f, 1.0f, 16.0f},
        glm::vec3(0.0f), {0.20f, 0.78f, 0.38f}, "Spawn", 0,
    });
    project.parts.push_back({
        "Stage", {0.0f, 0.5f, -10.0f}, {10.0f, 1.0f, 6.0f},
        glm::vec3(0.0f), {0.58f, 0.30f, 0.82f},
    });
    project.parts.push_back({
        "Plaza", {0.0f, -0.5f, 12.0f}, {24.0f, 1.0f, 24.0f},
        glm::vec3(0.0f), {0.32f, 0.55f, 0.38f},
    });
    project.script =
        "-- Showcase template\n"
        "print(\"Welcome to the plaza\")\n";
    return project;
}

bool SaveStudioProjectLocally(const StudioProject& project, std::string& error)
{
    if (!ValidateProject(project, error))
        return false;

    std::filesystem::path path;
    if (!ProjectPath(project.name, path, error))
        return false;
    std::error_code fileError;
    std::filesystem::create_directories(path.parent_path(), fileError);
    if (fileError)
    {
        error = "Could not create the Klyro Studio projects folder: " +
            fileError.message();
        return false;
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "Could not open the project file for saving";
        return false;
    }
    const std::string serialized = project.ToJson().dump(2);
    file.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
    file.flush();
    if (!file)
    {
        error = "Could not write the project file";
        return false;
    }
    return true;
}

bool LoadStudioProjectLocally(const std::string& name, StudioProject& project,
                              std::string& error)
{
    std::filesystem::path path;
    if (!ProjectPath(name, path, error))
        return false;
    std::error_code fileError;
    const uintmax_t size = std::filesystem::file_size(path, fileError);
    if (fileError)
    {
        error = "Could not read the project file: " + fileError.message();
        return false;
    }
    if (size > MaxProjectFileLength)
    {
        error = "Project file exceeds the maximum supported size";
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "Could not open the project file";
        return false;
    }
    std::string contents(static_cast<std::size_t>(size), '\0');
    file.read(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!file || file.peek() != std::char_traits<char>::eof())
    {
        error = "Project file changed or could not be read completely";
        return false;
    }
    const nlohmann::json data = nlohmann::json::parse(contents, nullptr, false);
    if (data.is_discarded())
    {
        error = "Project file contains invalid JSON";
        return false;
    }
    return StudioProject::FromJson(data, project, error);
}
