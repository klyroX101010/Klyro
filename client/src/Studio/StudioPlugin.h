#pragma once

#include "StudioProject.h"

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

struct StudioPluginManifest
{
    std::string id;
    std::string name;
    std::string version;
    std::string description;
    std::vector<std::string> capabilities;
    std::string script;
    std::string manifestHash;
};

struct StudioPluginGrant
{
    std::string id;
    std::string manifestHash;
    std::vector<std::string> capabilities;
};

bool ParseStudioPluginManifest(const nlohmann::json& data,
                               StudioPluginManifest& manifest,
                               std::string& error);
bool LoadStudioPluginManifests(std::vector<StudioPluginManifest>& manifests,
                               std::string& error);
bool CreateStudioPluginExample(std::string& error);

bool LoadStudioPluginGrants(std::vector<StudioPluginGrant>& grants,
                            std::string& error);
bool SaveStudioPluginGrants(const std::vector<StudioPluginGrant>& grants,
                            std::string& error);
bool StudioPluginHasGrant(const std::vector<StudioPluginGrant>& grants,
                          const StudioPluginManifest& manifest);
void RevokeStudioPlugin(std::vector<StudioPluginGrant>& grants,
                        const std::string& pluginId);
bool ApproveStudioPlugin(std::vector<StudioPluginGrant>& grants,
                         const StudioPluginManifest& manifest,
                         std::string& error);

bool RunStudioPlugin(StudioProject& project,
                     const StudioPluginManifest& manifest,
                     const std::vector<StudioPluginGrant>& grants,
                     std::string& output,
                     std::string& error);
