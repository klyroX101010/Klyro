#include "ClientSettings.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

namespace {

constexpr size_t MaxSettingsFileSize = 16384;
constexpr int MinKeyboardKey = 32;
constexpr int MaxKeyboardKey = 348;
constexpr int EscapeKeyCode = 256;

std::filesystem::path SettingsPath(std::string& error)
{
#ifdef _WIN32
    const char* base = std::getenv("APPDATA");
    const std::filesystem::path directory =
        base && *base ? std::filesystem::path(base) : std::filesystem::path();
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    const std::filesystem::path directory =
        xdg && *xdg ? std::filesystem::path(xdg) :
        home && *home ? std::filesystem::path(home) / ".config" :
                        std::filesystem::path();
#endif
    if (directory.empty())
    {
        error = "Could not locate the user settings directory";
        return {};
    }
    return directory / "Klyro" / "settings.json";
}

bool ReadNumber(const nlohmann::json& data, const char* name, float minimum,
                float maximum, float& value, std::string& error)
{
    const auto found = data.find(name);
    if (found == data.end() || !found->is_number())
    {
        error = std::string("Settings field '") + name + "' must be a number";
        return false;
    }
    const double parsed = found->get<double>();
    if (!std::isfinite(parsed) || parsed < minimum || parsed > maximum)
    {
        error = std::string("Settings field '") + name + "' is out of range";
        return false;
    }
    value = static_cast<float>(parsed);
    return true;
}

bool ReadKey(const nlohmann::json& data, const char* name, int& key,
             std::string& error)
{
    const auto found = data.find(name);
    if (found == data.end() || !found->is_number_integer())
    {
        error = std::string("Settings field '") + name + "' must be a key code";
        return false;
    }
    const long long parsed = found->get<long long>();
    if (parsed < MinKeyboardKey || parsed > MaxKeyboardKey ||
        parsed == EscapeKeyCode)
    {
        error = std::string("Settings field '") + name +
            "' is not a bindable keyboard key";
        return false;
    }
    key = static_cast<int>(parsed);
    return true;
}

bool ReadBool(const nlohmann::json& data, const char* name, bool& value,
              std::string& error)
{
    const auto found = data.find(name);
    if (found == data.end() || !found->is_boolean())
    {
        error = std::string("Settings field '") + name + "' must be a boolean";
        return false;
    }
    value = found->get<bool>();
    return true;
}

bool ReadInt(const nlohmann::json& data, const char* name, int minimum,
             int maximum, int& value, std::string& error)
{
    const auto found = data.find(name);
    if (found == data.end() || !found->is_number_integer())
    {
        error = std::string("Settings field '") + name + "' must be an integer";
        return false;
    }
    const long long parsed = found->get<long long>();
    if (parsed < minimum || parsed > maximum)
    {
        error = std::string("Settings field '") + name + "' is out of range";
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

}

nlohmann::json ClientSettings::ToJson() const
{
    return {
        {"version", 2},
        {"mouseSensitivity", mouseSensitivity},
        {"fieldOfView", fieldOfView},
        {"shiftLockEnabled", shiftLockEnabled},
        {"moveForwardKey", moveForwardKey},
        {"moveBackwardKey", moveBackwardKey},
        {"moveLeftKey", moveLeftKey},
        {"moveRightKey", moveRightKey},
        {"jumpKey", jumpKey},
        {"sprintKey", sprintKey},
        {"graphicsQuality", graphicsQuality == 3 ? 2 : graphicsQuality},
        {"ultraShadowQuality", graphicsQuality == 3},
        {"effectsEnabled", effectsEnabled},
        {"chatEnabled", chatEnabled},
        {"masterVolume", masterVolume},
        {"effectsVolume", effectsVolume},
        {"musicVolume", musicVolume},
    };
}

bool ClientSettings::FromJson(const nlohmann::json& data, ClientSettings& settings,
                              std::string& error)
{
    error.clear();
    if (!data.is_object() || !data.contains("version") ||
        !data["version"].is_number_integer() ||
        (data["version"] != 1 && data["version"] != 2) ||
        !data.contains("shiftLockEnabled") ||
        !data["shiftLockEnabled"].is_boolean())
    {
        error = "Settings document is invalid or uses an unsupported version";
        return false;
    }

    ClientSettings parsed;
    if (!ReadNumber(data, "mouseSensitivity", 0.02f, 0.30f,
                    parsed.mouseSensitivity, error) ||
        !ReadNumber(data, "fieldOfView", 50.0f, 100.0f,
                    parsed.fieldOfView, error) ||
        !ReadKey(data, "moveForwardKey", parsed.moveForwardKey, error) ||
        !ReadKey(data, "moveBackwardKey", parsed.moveBackwardKey, error) ||
        !ReadKey(data, "moveLeftKey", parsed.moveLeftKey, error) ||
        !ReadKey(data, "moveRightKey", parsed.moveRightKey, error) ||
        !ReadKey(data, "jumpKey", parsed.jumpKey, error) ||
        !ReadKey(data, "sprintKey", parsed.sprintKey, error))
        return false;

    const std::set<int> keys = {
        parsed.moveForwardKey, parsed.moveBackwardKey,
        parsed.moveLeftKey, parsed.moveRightKey, parsed.jumpKey,
        parsed.sprintKey,
    };
    if (keys.size() != 6)
    {
        error = "Movement, jump, and sprint bindings must be different keys";
        return false;
    }
    parsed.shiftLockEnabled = data["shiftLockEnabled"].get<bool>();
    if (data["version"] == 2)
    {
        if (!ReadInt(data, "graphicsQuality", 0, 2,
                     parsed.graphicsQuality, error) ||
            !ReadBool(data, "effectsEnabled", parsed.effectsEnabled, error) ||
            !ReadBool(data, "chatEnabled", parsed.chatEnabled, error) ||
            !ReadNumber(data, "masterVolume", 0.0f, 1.0f,
                        parsed.masterVolume, error) ||
            !ReadNumber(data, "effectsVolume", 0.0f, 1.0f,
                        parsed.effectsVolume, error) ||
            !ReadNumber(data, "musicVolume", 0.0f, 1.0f,
                        parsed.musicVolume, error))
            return false;

        const auto ultraShadowQuality = data.find("ultraShadowQuality");
        if (ultraShadowQuality != data.end())
        {
            if (!ultraShadowQuality->is_boolean())
            {
                error = "Settings field 'ultraShadowQuality' must be a boolean";
                return false;
            }
            if (ultraShadowQuality->get<bool>())
            {
                if (parsed.graphicsQuality != 2)
                {
                    error = "Ultra shadow quality requires the High compatibility setting";
                    return false;
                }
                parsed.graphicsQuality = 3;
            }
        }
    }
    settings = parsed;
    return true;
}

bool LoadClientSettings(ClientSettings& settings, std::string& error)
{
    error.clear();
    const std::filesystem::path path = SettingsPath(error);
    if (path.empty())
        return false;

    std::error_code fileError;
    const bool exists = std::filesystem::exists(path, fileError);
    if (fileError)
    {
        error = "Could not check the settings file: " + fileError.message();
        return false;
    }
    if (!exists)
        return true;

    const std::uintmax_t size = std::filesystem::file_size(path, fileError);
    if (fileError)
    {
        error = "Could not inspect the settings file: " + fileError.message();
        return false;
    }
    if (size > MaxSettingsFileSize)
    {
        error = "Settings file exceeds the 16 KB limit";
        return false;
    }

    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "Could not open the settings file";
        return false;
    }
    const std::string contents((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
    if (!file.good() && !file.eof())
    {
        error = "Could not read the settings file";
        return false;
    }

    try
    {
        const nlohmann::json data = nlohmann::json::parse(contents);
        return ClientSettings::FromJson(data, settings, error);
    }
    catch (const nlohmann::json::parse_error& failure)
    {
        error = std::string("Settings file contains invalid JSON: ") + failure.what();
        return false;
    }
}

bool SaveClientSettings(const ClientSettings& settings, std::string& error)
{
    ClientSettings validated;
    if (!ClientSettings::FromJson(settings.ToJson(), validated, error))
        return false;

    const std::filesystem::path path = SettingsPath(error);
    if (path.empty())
        return false;
    std::error_code fileError;
    std::filesystem::create_directories(path.parent_path(), fileError);
    if (fileError)
    {
        error = "Could not create the settings directory: " + fileError.message();
        return false;
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "Could not open the settings file for writing";
        return false;
    }
    file << settings.ToJson().dump(2) << '\n';
    file.close();
    if (!file)
    {
        error = "Could not write the settings file";
        return false;
    }
    error.clear();
    return true;
}
