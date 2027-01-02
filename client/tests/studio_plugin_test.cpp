#include "Studio/StudioPlugin.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

namespace {

nlohmann::json Manifest(const std::string& script,
                        const nlohmann::json& capabilities =
                            {"scene.read", "scene.edit", "studio.output"})
{
    return {
        {"manifestVersion", 1},
        {"id", "tests.scene-plugin"},
        {"name", "Scene plugin"},
        {"version", "1.0.0"},
        {"description", "A test plugin"},
        {"capabilities", capabilities},
        {"script", script},
    };
}

}

int main()
{
    StudioPluginManifest plugin;
    std::string error;
    assert(ParseStudioPluginManifest(
        Manifest("print(\"hello\")\nmove(\"Block\", 5, 1, 0)\n"),
        plugin, error));
    assert(plugin.manifestHash.size() == 64);
    assert(plugin.capabilities.size() == 3);

    StudioProject project;
    project.parts.push_back({
        "Block", {0.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 2.0f},
        glm::vec3(0.0f), {0.25f, 0.62f, 0.9f},
    });
    std::vector<StudioPluginGrant> grants = {
        {plugin.id, plugin.manifestHash, plugin.capabilities},
    };
    std::string output;
    assert(RunStudioPlugin(project, plugin, grants, output, error));
    assert(project.parts[0].position.x == 5.0f);
    assert(output == "hello");

    StudioPluginManifest readOnlyPlugin;
    assert(ParseStudioPluginManifest(
        Manifest("move(\"Block\", 9, 1, 0)\n",
                 {"scene.read", "studio.output"}),
        readOnlyPlugin, error));
    grants = {{readOnlyPlugin.id, readOnlyPlugin.manifestHash,
               readOnlyPlugin.capabilities}};
    assert(RunStudioPlugin(project, readOnlyPlugin, grants, output, error));
    assert(project.parts[0].position.x == 5.0f);

    readOnlyPlugin.script = "move(\"Block\", 12, 1, 0)\n";
    assert(!RunStudioPlugin(project, readOnlyPlugin, grants, output, error));
    assert(project.parts[0].position.x == 5.0f);

    auto invalidCapability = Manifest("print(\"hello\")\n",
                                      {"scene.read", "native.execute"});
    assert(!ParseStudioPluginManifest(invalidCapability, plugin, error));
    auto invalidId = Manifest("print(\"hello\")\n");
    invalidId["id"] = "../native-plugin";
    assert(!ParseStudioPluginManifest(invalidId, plugin, error));
    auto invalidVersion = Manifest("print(\"hello\")\n");
    invalidVersion["manifestVersion"] = 2;
    assert(!ParseStudioPluginManifest(invalidVersion, plugin, error));
}
