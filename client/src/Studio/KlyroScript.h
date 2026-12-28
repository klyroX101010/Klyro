#pragma once

#include "StudioProject.h"

#include <string>
#include <unordered_map>
#include <vector>

struct KlyroScriptTimer
{
    float remainingSeconds = 0.0f;
    std::string functionName;
};

struct KlyroScriptLoop
{
    float intervalSeconds = 1.0f;
    float remainingSeconds = 1.0f;
    std::string functionName;
};

struct KlyroScriptTouchEvent
{
    std::string partName;
    std::string functionName;
    bool touching = false;
};

struct KlyroScriptUseEvent
{
    std::string partName;
    std::string functionName;
};

struct KlyroScriptRuntime
{
    std::unordered_map<std::string, float> variables;
    std::vector<KlyroScriptTimer> timers;
    std::vector<KlyroScriptLoop> loops;
    std::vector<KlyroScriptTouchEvent> touchEvents;
    std::vector<KlyroScriptUseEvent> useEvents;
    std::vector<std::string> joinFunctions;
    std::vector<std::string> leaveFunctions;
};

struct KlyroScriptResult
{
    bool ok = false;
    std::string output;
    std::string error;

    // Gameplay effects requested by the script. The host applies these to the
    // player that triggered the event, or to every player for timer callbacks.
    int coinsDelta = 0;
    bool hasHealth = false;
    int health = 100;
    bool hasTeam = false;
    std::string team;
    bool hasTeleport = false;
    glm::vec3 teleport{0.0f};
    bool roundEnded = false;
};

KlyroScriptResult RunKlyroScript(StudioProject& project,
                                 KlyroScriptRuntime* runtime = nullptr);
KlyroScriptResult RunKlyroScriptFunction(StudioProject& project,
                                         KlyroScriptRuntime& runtime,
                                         const std::string& functionName);
