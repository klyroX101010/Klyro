#include "StudioProject.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <utility>

namespace {

constexpr size_t MaxParts = 256;
constexpr size_t MaxPrefabs = 24;
constexpr size_t MaxPrefabParts = 64;
constexpr size_t MaxScriptLength = 16384;
constexpr size_t MaxProjectFileLength = 524288;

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
           ValidSingleLineText(part.group, 48, true);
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
        if (!item["damage"].is_number_integer())
        {
            error = "Project scene part damage must be an integer";
            return false;
        }
        const long long damage = item["damage"].get<long long>();
        if (damage < 0 || damage > 100)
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
        project.prefabs.size() > MaxPrefabs)
    {
        error = "Project fields are invalid or exceed their size limits";
        return false;
    }

    for (size_t i = 0; i < project.parts.size(); ++i)
    {
        const StudioPart& part = project.parts[i];
        if (!ValidPart(part))
        {
            error = "A scene part has invalid values";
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
            if (!ValidPart(part))
            {
                error = "A prefab part has invalid values";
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

    return {
        {"version", 1},
        {"name", name},
        {"description", description},
        {"script", script},
        {"parts", PartsToJson(parts)},
        {"prefabs", std::move(serializedPrefabs)},
    };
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
    const std::string contents((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    const nlohmann::json data = nlohmann::json::parse(contents, nullptr, false);
    if (data.is_discarded())
    {
        error = "Project file contains invalid JSON";
        return false;
    }
    return StudioProject::FromJson(data, project, error);
}
