#pragma once

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <string>
#include <vector>

struct StudioKeyframe
{
    float timeSeconds = 0.0f;
    glm::vec3 position{0.0f};
    glm::vec3 rotation{0.0f};
    glm::vec3 size{1.0f};
};

struct StudioAnimationTrack
{
    std::string partName;
    std::vector<StudioKeyframe> keyframes;
};

struct StudioAnimation
{
    std::string name;
    float durationSeconds = 2.0f;
    bool loop = true;
    std::vector<StudioAnimationTrack> tracks;
};

struct StudioGuiElement
{
    std::string id;
    std::string type = "Frame";
    float x = 0.1f;
    float y = 0.1f;
    float width = 0.3f;
    float height = 0.1f;
    std::string text;
    std::string image = "Checker";
    glm::vec3 color{0.16f, 0.24f, 0.36f};
    std::string layout = "Absolute";
    std::string scriptFunction;
};

struct StudioRect
{
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct StudioPart;

bool ValidateStudioFeatures(const std::vector<StudioAnimation>& animations,
                            const std::vector<StudioGuiElement>& guiElements,
                            const std::vector<StudioPart>& parts,
                            const std::string& script,
                            std::string& error);
bool ParseStudioAnimations(const nlohmann::json& data,
                           std::vector<StudioAnimation>& animations,
                           std::string& error);
bool ParseStudioGuiElements(const nlohmann::json& data,
                            std::vector<StudioGuiElement>& elements,
                            std::string& error);
nlohmann::json StudioAnimationsToJson(
    const std::vector<StudioAnimation>& animations);
nlohmann::json StudioGuiElementsToJson(
    const std::vector<StudioGuiElement>& elements);
std::vector<std::string> StudioScriptFunctions(const std::string& script);

StudioKeyframe SampleStudioAnimation(const StudioAnimation& animation,
                                    const StudioAnimationTrack& track,
                                    float timeSeconds);
StudioRect ResolveStudioGuiLayout(const StudioGuiElement& element,
                                  float screenWidth, float screenHeight);
