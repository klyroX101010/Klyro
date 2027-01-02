#include "Core/ClientSettings.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

int main()
{
    ClientSettings defaults;
    ClientSettings parsed;
    std::string error;
    assert(ClientSettings::FromJson(defaults.ToJson(), parsed, error));
    assert(parsed.mouseSensitivity == defaults.mouseSensitivity);
    assert(parsed.fieldOfView == defaults.fieldOfView);
    assert(parsed.moveForwardKey == defaults.moveForwardKey);
    assert(parsed.graphicsQuality == defaults.graphicsQuality);
    assert(parsed.effectsEnabled == defaults.effectsEnabled);
    assert(parsed.chatEnabled == defaults.chatEnabled);
    assert(parsed.masterVolume == defaults.masterVolume);

    ClientSettings ultra = defaults;
    ultra.graphicsQuality = 3;
    const nlohmann::json ultraJson = ultra.ToJson();
    assert(ultraJson["graphicsQuality"] == 2);
    assert(ultraJson["ultraShadowQuality"] == true);
    assert(ClientSettings::FromJson(ultraJson, parsed, error));
    assert(parsed.graphicsQuality == 3);

    nlohmann::json legacyQuality = defaults.ToJson();
    legacyQuality.erase("ultraShadowQuality");
    legacyQuality["graphicsQuality"] = 2;
    assert(ClientSettings::FromJson(legacyQuality, parsed, error));
    assert(parsed.graphicsQuality == 2);

    nlohmann::json versionOne = defaults.ToJson();
    versionOne["version"] = 1;
    versionOne.erase("graphicsQuality");
    versionOne.erase("effectsEnabled");
    versionOne.erase("chatEnabled");
    versionOne.erase("masterVolume");
    versionOne.erase("effectsVolume");
    versionOne.erase("musicVolume");
    assert(ClientSettings::FromJson(versionOne, parsed, error));

    nlohmann::json invalid = defaults.ToJson();
    invalid["fieldOfView"] = 120.0;
    assert(!ClientSettings::FromJson(invalid, parsed, error));

    invalid = defaults.ToJson();
    invalid["jumpKey"] = invalid["moveForwardKey"];
    assert(!ClientSettings::FromJson(invalid, parsed, error));

    invalid = defaults.ToJson();
    invalid["jumpKey"] = 256;
    assert(!ClientSettings::FromJson(invalid, parsed, error));

    invalid = defaults.ToJson();
    invalid["graphicsQuality"] = 9;
    assert(!ClientSettings::FromJson(invalid, parsed, error));

    invalid = defaults.ToJson();
    invalid["ultraShadowQuality"] = "true";
    assert(!ClientSettings::FromJson(invalid, parsed, error));

    invalid = defaults.ToJson();
    invalid["ultraShadowQuality"] = true;
    assert(!ClientSettings::FromJson(invalid, parsed, error));

    invalid = defaults.ToJson();
    invalid["masterVolume"] = 1.5;
    assert(!ClientSettings::FromJson(invalid, parsed, error));
}
