#include "StudioPlugin.h"

#include "KlyroScript.h"

#include <openssl/sha.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

namespace {

constexpr std::size_t MaxManifestBytes = 32 * 1024;
constexpr std::size_t MaxPlugins = 32;
constexpr std::size_t MaxGrants = 64;
constexpr std::size_t MaxScriptBytes = 16 * 1024;
const std::set<std::string> AllowedCapabilities = {
    "scene.read", "scene.edit", "studio.output",
};

std::filesystem::path StudioDirectory()
{
    const char* home = std::getenv(
#ifdef _WIN32
        "USERPROFILE"
#else
        "HOME"
#endif
    );
    if (!home || *home == '\0')
        return {};
    return std::filesystem::path(home) / "Documents" / "KlyroStudio";
}

bool ValidText(const std::string& value, std::size_t maxLength, bool allowEmpty)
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

bool ValidPluginId(const std::string& id)
{
    if (id.size() < 3 || id.size() > 64 ||
        id.front() == '.' || id.back() == '.' || id.front() == '-' ||
        id.back() == '-')
        return false;
    bool previousSeparator = false;
    for (unsigned char character : id)
    {
        const bool separator = character == '.' || character == '-';
        if (!((character >= 'a' && character <= 'z') ||
              (character >= '0' && character <= '9') || separator) ||
            (separator && previousSeparator))
            return false;
        previousSeparator = separator;
    }
    return true;
}

bool ValidHash(const std::string& hash)
{
    return hash.size() == 64 &&
        std::all_of(hash.begin(), hash.end(), [](unsigned char character)
        {
            return (character >= '0' && character <= '9') ||
                   (character >= 'a' && character <= 'f');
        });
}

bool ValidCapabilities(const std::vector<std::string>& capabilities)
{
    if (capabilities.size() > AllowedCapabilities.size())
        return false;
    std::set<std::string> unique;
    for (const std::string& capability : capabilities)
    {
        if (!AllowedCapabilities.contains(capability) ||
            !unique.insert(capability).second)
            return false;
    }
    return true;
}

std::string ManifestDigest(const nlohmann::json& manifest)
{
    const std::string canonical = manifest.dump();
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(reinterpret_cast<const unsigned char*>(canonical.data()),
           canonical.size(), digest.data());
    static constexpr char Hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(digest.size() * 2);
    for (unsigned char byte : digest)
    {
        result.push_back(Hex[byte >> 4]);
        result.push_back(Hex[byte & 0x0f]);
    }
    return result;
}

nlohmann::json ManifestJson(const StudioPluginManifest& manifest)
{
    return {
        {"manifestVersion", 1},
        {"id", manifest.id},
        {"name", manifest.name},
        {"version", manifest.version},
        {"description", manifest.description},
        {"capabilities", manifest.capabilities},
        {"script", manifest.script},
    };
}

std::filesystem::path GrantsPath()
{
    const std::filesystem::path directory = StudioDirectory();
    return directory.empty() ? std::filesystem::path{} :
                               directory / "plugin-permissions.json";
}

bool ReadJsonFile(const std::filesystem::path& path, std::size_t maxBytes,
                  nlohmann::json& data, std::string& error)
{
    std::error_code fileError;
    const std::uintmax_t size = std::filesystem::file_size(path, fileError);
    if (fileError)
    {
        error = "Could not read " + path.filename().string() + ": " +
                fileError.message();
        return false;
    }
    if (size > maxBytes)
    {
        error = path.filename().string() + " exceeds the supported size limit";
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "Could not open " + path.filename().string();
        return false;
    }
    const std::string contents((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    data = nlohmann::json::parse(contents, nullptr, false);
    if (data.is_discarded())
    {
        error = path.filename().string() + " contains invalid JSON";
        return false;
    }
    return true;
}

bool ParseGrant(const nlohmann::json& data, StudioPluginGrant& grant)
{
    if (!data.is_object() || !data.contains("id") || !data["id"].is_string() ||
        !data.contains("manifestHash") || !data["manifestHash"].is_string() ||
        !data.contains("capabilities") || !data["capabilities"].is_array())
        return false;
    grant.id = data["id"].get<std::string>();
    grant.manifestHash = data["manifestHash"].get<std::string>();
    if (!ValidPluginId(grant.id) || !ValidHash(grant.manifestHash) ||
        data["capabilities"].size() > AllowedCapabilities.size())
        return false;
    for (const nlohmann::json& capability : data["capabilities"])
    {
        if (!capability.is_string())
            return false;
        grant.capabilities.push_back(capability.get<std::string>());
    }
    return ValidCapabilities(grant.capabilities);
}

}

bool ParseStudioPluginManifest(const nlohmann::json& data,
                               StudioPluginManifest& manifest,
                               std::string& error)
{
    static const std::set<std::string> Fields = {
        "manifestVersion", "id", "name", "version", "description",
        "capabilities", "script",
    };
    if (!data.is_object() || data.size() != Fields.size())
    {
        error = "Plugin manifest must contain exactly the supported fields";
        return false;
    }
    for (auto field = data.begin(); field != data.end(); ++field)
    {
        if (!Fields.contains(field.key()))
        {
            error = "Plugin manifest contains an unsupported field";
            return false;
        }
    }
    if (!data.contains("manifestVersion") ||
        !data["manifestVersion"].is_number_integer() ||
        data["manifestVersion"] != 1 ||
        !data.contains("id") || !data["id"].is_string() ||
        !data.contains("name") || !data["name"].is_string() ||
        !data.contains("version") || !data["version"].is_string() ||
        !data.contains("description") || !data["description"].is_string() ||
        !data.contains("capabilities") || !data["capabilities"].is_array() ||
        !data.contains("script") || !data["script"].is_string())
    {
        error = "Plugin manifest is missing a required field or uses an unsupported version";
        return false;
    }

    StudioPluginManifest parsed;
    parsed.id = data["id"].get<std::string>();
    parsed.name = data["name"].get<std::string>();
    parsed.version = data["version"].get<std::string>();
    parsed.description = data["description"].get<std::string>();
    parsed.script = data["script"].get<std::string>();
    if (!ValidPluginId(parsed.id) ||
        !ValidText(parsed.name, 64, false) ||
        !ValidText(parsed.version, 32, false) ||
        !ValidText(parsed.description, 256, true) ||
        !ValidText(parsed.script, MaxScriptBytes, false) ||
        data["capabilities"].size() > AllowedCapabilities.size())
    {
        error = "Plugin manifest fields are invalid or exceed their size limits";
        return false;
    }
    for (const nlohmann::json& capability : data["capabilities"])
    {
        if (!capability.is_string())
        {
            error = "Plugin capabilities must be text";
            return false;
        }
        parsed.capabilities.push_back(capability.get<std::string>());
    }
    if (!ValidCapabilities(parsed.capabilities))
    {
        error = "Plugin manifest requests an unsupported or duplicate capability";
        return false;
    }
    if (std::find(parsed.capabilities.begin(), parsed.capabilities.end(),
                  "scene.read") == parsed.capabilities.end())
    {
        error = "Plugin manifests must request scene.read";
        return false;
    }
    parsed.manifestHash = ManifestDigest(ManifestJson(parsed));
    manifest = std::move(parsed);
    error.clear();
    return true;
}

bool LoadStudioPluginManifests(std::vector<StudioPluginManifest>& manifests,
                               std::string& error)
{
    manifests.clear();
    error.clear();
    const std::filesystem::path studioDirectory = StudioDirectory();
    if (studioDirectory.empty())
    {
        error = "Could not locate the user home directory for Studio plugins";
        return false;
    }
    const std::filesystem::path directory = studioDirectory / "Plugins";
    std::error_code directoryError;
    const bool directoryExists = std::filesystem::exists(directory, directoryError);
    if (directoryError)
    {
        error = "Could not inspect the Studio plugin folder: " +
                directoryError.message();
        return false;
    }
    if (!directoryExists)
        return true;
    const bool isDirectory = std::filesystem::is_directory(directory, directoryError);
    if (directoryError)
    {
        error = "Could not inspect the Studio plugin folder: " +
                directoryError.message();
        return false;
    }
    if (!isDirectory)
    {
        error = "Studio plugin location is not a directory";
        return false;
    }

    std::set<std::string> ids;
    std::size_t inspected = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory, directoryError))
    {
        if (directoryError)
        {
            error = "Could not list Studio plugin manifests: " +
                    directoryError.message();
            return false;
        }
        const std::string filename = entry.path().filename().string();
        std::error_code entryError;
        if (!entry.is_regular_file(entryError))
        {
            if (entryError)
            {
                error = "Could not inspect a Studio plugin manifest: " +
                        entryError.message();
                return false;
            }
            continue;
        }
        if (filename.size() < 18 ||
            filename.compare(filename.size() - 18, 18, ".klyro-plugin.json") != 0)
            continue;
        if (++inspected > MaxPlugins)
        {
            error = "Studio plugin folder exceeds the 32-manifest limit";
            return false;
        }
        nlohmann::json data;
        std::string parseError;
        if (!ReadJsonFile(entry.path(), MaxManifestBytes, data, parseError))
        {
            error = parseError;
            return false;
        }
        StudioPluginManifest manifest;
        if (!ParseStudioPluginManifest(data, manifest, parseError))
        {
            error = entry.path().filename().string() + ": " + parseError;
            return false;
        }
        if (!ids.insert(manifest.id).second)
        {
            error = "Studio plugin manifests contain duplicate ID '" + manifest.id + "'";
            return false;
        }
        manifests.push_back(std::move(manifest));
    }
    if (directoryError)
    {
        error = "Could not list Studio plugin manifests: " + directoryError.message();
        return false;
    }
    return true;
}

bool CreateStudioPluginExample(std::string& error)
{
    const std::filesystem::path studioDirectory = StudioDirectory();
    if (studioDirectory.empty())
    {
        error = "Could not locate the user home directory for Studio plugins";
        return false;
    }
    const std::filesystem::path directory = studioDirectory / "Plugins";
    std::error_code fileError;
    std::filesystem::create_directories(directory, fileError);
    if (fileError)
    {
        error = "Could not create the Studio plugin folder: " + fileError.message();
        return false;
    }
    const std::filesystem::path path =
        directory / "sample-studio-plugin.klyro-plugin.json";
    if (std::filesystem::exists(path, fileError))
    {
        error = fileError ? "Could not inspect the example plugin file: " +
                                fileError.message()
                          : "The example plugin manifest already exists";
        return false;
    }
    const nlohmann::json manifest = {
        {"manifestVersion", 1},
        {"id", "klyro.sample.scene-accent"},
        {"name", "Scene accent"},
        {"version", "1.0.0"},
        {"description", "Adds a small accent part to the current scene."},
        {"capabilities", {"scene.read", "scene.edit", "studio.output"}},
        {"script", "print(\"Adding a scene accent\")\n"
                   "part(\"PluginAccent\", 0, 3, 0, 1, 1, 1)\n"},
    };
    std::ofstream file(path, std::ios::binary | std::ios::out);
    const std::string contents = manifest.dump(2);
    if (!file || !file.write(contents.data(),
                             static_cast<std::streamsize>(contents.size())))
    {
        error = "Could not write the example Studio plugin manifest";
        return false;
    }
    error.clear();
    return true;
}

bool LoadStudioPluginGrants(std::vector<StudioPluginGrant>& grants,
                            std::string& error)
{
    grants.clear();
    const std::filesystem::path path = GrantsPath();
    if (path.empty())
    {
        error = "Could not locate the user home directory for plugin permissions";
        return false;
    }
    std::error_code fileError;
    if (!std::filesystem::exists(path, fileError))
    {
        if (fileError)
        {
            error = "Could not inspect Studio plugin permissions: " +
                    fileError.message();
            return false;
        }
        error.clear();
        return true;
    }
    nlohmann::json data;
    if (!ReadJsonFile(path, 32 * 1024, data, error))
        return false;
    if (!data.is_object() || !data.contains("version") ||
        !data["version"].is_number_integer() || data["version"] != 1 ||
        !data.contains("grants") || !data["grants"].is_array() ||
        data["grants"].size() > MaxGrants)
    {
        error = "Studio plugin permission file is invalid";
        return false;
    }
    std::set<std::string> ids;
    for (const nlohmann::json& item : data["grants"])
    {
        StudioPluginGrant grant;
        if (!ParseGrant(item, grant) || !ids.insert(grant.id).second)
        {
            error = "Studio plugin permission file contains an invalid grant";
            return false;
        }
        grants.push_back(std::move(grant));
    }
    error.clear();
    return true;
}

bool SaveStudioPluginGrants(const std::vector<StudioPluginGrant>& grants,
                            std::string& error)
{
    if (grants.size() > MaxGrants)
    {
        error = "Studio plugin permission list exceeds the supported limit";
        return false;
    }
    nlohmann::json serialized = nlohmann::json::array();
    std::set<std::string> ids;
    for (const StudioPluginGrant& grant : grants)
    {
        if (!ValidPluginId(grant.id) || !ValidHash(grant.manifestHash) ||
            !ValidCapabilities(grant.capabilities) ||
            !ids.insert(grant.id).second)
        {
            error = "Studio plugin permission list contains an invalid grant";
            return false;
        }
        serialized.push_back({
            {"id", grant.id},
            {"manifestHash", grant.manifestHash},
            {"capabilities", grant.capabilities},
        });
    }
    const std::filesystem::path path = GrantsPath();
    if (path.empty())
    {
        error = "Could not locate the user home directory for plugin permissions";
        return false;
    }
    std::error_code fileError;
    std::filesystem::create_directories(path.parent_path(), fileError);
    if (fileError)
    {
        error = "Could not create the Studio settings folder: " + fileError.message();
        return false;
    }
    const nlohmann::json document = {{"version", 1}, {"grants", serialized}};
    const std::string contents = document.dump(2);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file || !file.write(contents.data(),
                             static_cast<std::streamsize>(contents.size())))
    {
        error = "Could not save Studio plugin permissions";
        return false;
    }
    error.clear();
    return true;
}

bool StudioPluginHasGrant(const std::vector<StudioPluginGrant>& grants,
                          const StudioPluginManifest& manifest)
{
    const auto grant = std::find_if(grants.begin(), grants.end(),
        [&](const StudioPluginGrant& item)
        {
            return item.id == manifest.id &&
                   item.manifestHash == manifest.manifestHash;
        });
    if (grant == grants.end())
        return false;
    return std::all_of(manifest.capabilities.begin(), manifest.capabilities.end(),
        [&](const std::string& capability)
        {
            return std::find(grant->capabilities.begin(), grant->capabilities.end(),
                             capability) != grant->capabilities.end();
        });
}

void RevokeStudioPlugin(std::vector<StudioPluginGrant>& grants,
                        const std::string& pluginId)
{
    std::erase_if(grants, [&](const StudioPluginGrant& grant)
    {
        return grant.id == pluginId;
    });
}

bool ApproveStudioPlugin(std::vector<StudioPluginGrant>& grants,
                         const StudioPluginManifest& manifest,
                         std::string& error)
{
    StudioPluginManifest validated;
    if (!ParseStudioPluginManifest(ManifestJson(manifest), validated, error))
        return false;
    std::vector<StudioPluginGrant> updated = grants;
    RevokeStudioPlugin(updated, validated.id);
    updated.push_back({validated.id, validated.manifestHash, validated.capabilities});
    if (!SaveStudioPluginGrants(updated, error))
        return false;
    grants = std::move(updated);
    return true;
}

bool RunStudioPlugin(StudioProject& project,
                     const StudioPluginManifest& manifest,
                     const std::vector<StudioPluginGrant>& grants,
                     std::string& output,
                     std::string& error)
{
    StudioPluginManifest validated;
    if (!ParseStudioPluginManifest(ManifestJson(manifest), validated, error))
        return false;
    if (!StudioPluginHasGrant(grants, validated))
    {
        error = "Plugin permissions have not been approved for this manifest";
        return false;
    }
    if (std::find(validated.capabilities.begin(), validated.capabilities.end(),
                  "scene.read") == validated.capabilities.end())
    {
        error = "Plugin must request scene.read before it can run";
        return false;
    }

    StudioProject sandbox = project;
    sandbox.script = validated.script;
    KlyroScriptRuntime runtime;
    const KlyroScriptResult result = RunKlyroScript(sandbox, &runtime);
    if (!result.ok)
    {
        error = result.error;
        return false;
    }
    const bool canEdit = std::find(validated.capabilities.begin(),
                                   validated.capabilities.end(), "scene.edit") !=
                             validated.capabilities.end();
    if (canEdit)
    {
        project.parts = std::move(sandbox.parts);
        project.prefabs = std::move(sandbox.prefabs);
    }
    const bool canShowOutput =
        std::find(validated.capabilities.begin(), validated.capabilities.end(),
                  "studio.output") != validated.capabilities.end();
    output = canShowOutput ? result.output : std::string{};
    error.clear();
    return true;
}
