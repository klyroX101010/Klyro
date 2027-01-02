#include "Studio/StudioProject.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <string>
#include <utility>

namespace {

StudioPart MakePart(const std::string& name)
{
    StudioPart part;
    part.name = name;
    return part;
}

StudioAnimation MakeAnimation()
{
    StudioAnimation animation;
    animation.name = "Move";
    animation.durationSeconds = 2.0f;
    StudioAnimationTrack track;
    track.partName = "Block";
    track.keyframes.push_back({0.0f, {0, 0, 0}, {0, 0, 0}, {1, 1, 1}});
    track.keyframes.push_back({2.0f, {4, 2, 0}, {0, 90, 0}, {2, 2, 2}});
    animation.tracks.push_back(std::move(track));
    return animation;
}

} // namespace

int main()
{
    StudioProject project;
    project.script = "function(\"startGame\")\nend()\n";
    project.parts.push_back(MakePart("Block"));
    project.parts[0].meshName = "Imported";
    project.animations.push_back(MakeAnimation());

    StudioGuiElement button;
    button.id = "StartButton";
    button.type = "Button";
    button.text = "Start";
    button.scriptFunction = "startGame";
    button.layout = "Center";
    project.guiElements.push_back(button);
    project.geometryExtensions["terrain"] = {{"width", 2}, {"height", 2}};
    project.geometryExtensions["meshes"] = nlohmann::json::array({
        {{"assetType", "mesh"}, {"assetId", "asset-1"}, {"name", "Imported"},
         {"sourceFormat", "glb"}, {"mimeType", "model/gltf-binary"},
         {"sizeBytes", 64}, {"sha256", "abc"},
         {"metadata", {{"triangleCount", 12}}},
         {"payload", "bounded-test-data"}},
    });

    std::string error;
    StudioProject loaded;
    assert(StudioProject::FromJson(project.ToJson(), loaded, error));
    assert(loaded.animations.size() == 1);
    assert(loaded.parts[0].meshName == "Imported");
    assert(loaded.guiElements.size() == 1);
    assert(loaded.guiElements[0].scriptFunction == "startGame");
    assert(loaded.geometryExtensions["terrain"]["width"] == 2);
    assert(loaded.geometryExtensions["meshes"][0]["metadata"]["triangleCount"] == 12);
    assert(loaded.geometryExtensions["meshes"][0]["payload"] == "bounded-test-data");
    assert(loaded.geometryExtensions["meshes"][0]["assetId"].is_string());

    StudioKeyframe halfway = SampleStudioAnimation(
        loaded.animations[0], loaded.animations[0].tracks[0], 1.0f);
    assert(std::abs(halfway.position.x - 2.0f) < 0.001f);
    assert(std::abs(halfway.rotation.y - 45.0f) < 0.001f);
    StudioKeyframe looped = SampleStudioAnimation(
        loaded.animations[0], loaded.animations[0].tracks[0], 2.5f);
    assert(std::abs(looped.position.x - 1.0f) < 0.001f);

    StudioRect centered = ResolveStudioGuiLayout(button, 1000.0f, 600.0f);
    assert(std::abs(centered.x - 350.0f) < 0.001f);
    assert(std::abs(centered.y - 270.0f) < 0.001f);

    nlohmann::json legacy = {
        {"version", 1},
        {"name", "Legacy"},
        {"script", ""},
        {"parts", nlohmann::json::array({{
            {"name", "Block"},
            {"position", {0, 0, 0}},
            {"size", {1, 1, 1}},
            {"rotation", {0, 0, 0}},
            {"color", {0.25, 0.62, 0.9}},
        }})},
    };
    StudioProject oldProject;
    assert(StudioProject::FromJson(legacy, oldProject, error));
    assert(oldProject.animations.empty() && oldProject.guiElements.empty());
    assert(oldProject.ToJson()["animations"].empty());
    assert(oldProject.ToJson()["guiElements"].empty());

    nlohmann::json invalid = project.ToJson();
    invalid["animations"][0]["tracks"][0]["keyframes"][1]["timeSeconds"] = 0;
    StudioProject rejected;
    assert(!StudioProject::FromJson(invalid, rejected, error));

    invalid = project.ToJson();
    invalid["guiElements"][0]["width"] = 2.0;
    assert(!StudioProject::FromJson(invalid, rejected, error));

    invalid = project.ToJson();
    invalid["guiElements"][0]["image"] = "external-file.png";
    assert(!StudioProject::FromJson(invalid, rejected, error));

    invalid = project.ToJson();
    invalid["script"] = "print(\"startGame\")";
    assert(!StudioProject::FromJson(invalid, rejected, error));

    invalid = project.ToJson();
    invalid["meshes"] = "not a structured geometry payload";
    assert(!StudioProject::FromJson(invalid, rejected, error));

    invalid = project.ToJson();
    invalid["meshes"] = nlohmann::json::array();
    assert(!StudioProject::FromJson(invalid, rejected, error));
}
