#include "Studio/KlyroScript.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

int main()
{
    StudioProject project = CreateDefaultStudioProject();
    std::string error;
    project.script = "remove(\"SpawnPlatform\")";

    KlyroScriptResult result = RunKlyroScript(project);
    assert(result.ok);
    assert(project.parts.size() == 1);

    project.script = "remove(\"Missing\")";
    result = RunKlyroScript(project);
    assert(!result.ok);

    project = CreateDefaultStudioProject();
    project.script = "hazard(\"Part\", 25)\nspawn(\"SpawnPlatform\")";
    result = RunKlyroScript(project);
    assert(result.ok);
    assert(project.parts[1].kind == "Hazard");
    assert(project.parts[1].damage == 25);
    assert(project.parts[0].kind == "Spawn");

    project.script = "hazard(\"Part\", 0)";
    result = RunKlyroScript(project);
    assert(!result.ok);
    assert(project.parts[1].damage == 25);

    StudioProject roundTrip;
    assert(StudioProject::FromJson(project.ToJson(), roundTrip, error));
    assert(roundTrip.parts[1].kind == "Hazard");
    assert(roundTrip.parts[1].damage == 25);
    nlohmann::json legacy = CreateDefaultStudioProject().ToJson();
    for (auto& part : legacy["parts"])
    {
        part.erase("kind");
        part.erase("damage");
    }
    assert(StudioProject::FromJson(legacy, roundTrip, error));
    assert(roundTrip.parts[0].kind == "Part");

    project = CreateDefaultStudioProject();
    project.script =
        "part(\"TouchBlock\", 0, 1, 0, 2, 2, 2)\n"
        "set(\"count\", 0)\n"
        "function(\"touch\")\n"
        "add(\"count\", 1)\n"
        "printVar(\"count\")\n"
        "end()\n"
        "after(2, \"touch\")\n"
        "onTouch(\"TouchBlock\", \"touch\")";
    KlyroScriptRuntime runtime;
    result = RunKlyroScript(project, &runtime);
    assert(result.ok);
    assert(runtime.timers.size() == 1);
    assert(runtime.timers[0].remainingSeconds == 2.0f);
    assert(runtime.touchEvents.size() == 1);
    result = RunKlyroScriptFunction(project, runtime, "touch");
    assert(result.ok);
    assert(result.output == "1");
    assert(runtime.variables["count"] == 1.0f);

    project.script =
        "function(\"touch\")\nprint(\"Triggered\")\nend()\n"
        "onTouch(\"Missing\", \"touch\")";
    result = RunKlyroScript(project, &runtime);
    assert(!result.ok);
    assert(runtime.timers.size() == 1);
    assert(runtime.touchEvents.size() == 1);

    project = CreateDefaultStudioProject();
    project.script =
        "set(\"width\", 4)\n"
        "function(\"build\")\n"
        "part(\"Wall\", 0, 1, 0, width, 2, 1)\n"
        "add(\"width\", 1)\n"
        "end()\n"
        "call(\"build\")\n"
        "move(\"Part\", width, 1, 0)\n"
        "printVar(\"width\")";
    result = RunKlyroScript(project);
    assert(result.ok);
    assert(project.parts.size() == 3);
    assert(project.parts[2].name == "Wall");
    assert(project.parts[2].size.x == 4.0f);
    assert(project.parts[1].position.x == 5.0f);
    assert(result.output == "5");

    const StudioProject beforeFailure = project;
    project.script = "move(\"Part\", 9, 1, 0)\nunknown()";
    result = RunKlyroScript(project);
    assert(!result.ok);
    assert(project.parts[1].position.x == beforeFailure.parts[1].position.x);

    // Materials, textures, groups, and prefabs survive save and load.
    project = CreateDefaultStudioProject();
    project.parts[1].material = "Metal";
    project.parts[1].texture = "Checker";
    project.parts[1].group = "Tower";
    StudioPrefab prefab;
    prefab.name = "Tower";
    StudioPart prefabPart = project.parts[1];
    prefabPart.position = glm::vec3(0.0f);
    prefab.parts.push_back(prefabPart);
    project.prefabs.push_back(prefab);
    const nlohmann::json saved = project.ToJson();
    assert(saved["parts"][1]["material"] == "Metal");
    assert(saved["parts"][1]["texture"] == "Checker");
    assert(saved["parts"][1]["group"] == "Tower");
    assert(saved["prefabs"].size() == 1);
    StudioProject loadedProject;
    assert(StudioProject::FromJson(saved, loadedProject, error));
    assert(loadedProject.parts[1].material == "Metal");
    assert(loadedProject.parts[1].texture == "Checker");
    assert(loadedProject.parts[1].group == "Tower");
    assert(loadedProject.prefabs.size() == 1);
    assert(loadedProject.prefabs[0].name == "Tower");
    assert(loadedProject.prefabs[0].parts.size() == 1);
    nlohmann::json legacyProject = saved;
    for (auto& part : legacyProject["parts"])
    {
        part.erase("material");
        part.erase("texture");
        part.erase("group");
    }
    legacyProject.erase("prefabs");
    assert(StudioProject::FromJson(legacyProject, loadedProject, error));
    assert(loadedProject.parts[1].material == "Plastic");
    assert(loadedProject.parts[1].texture == "None");
    assert(loadedProject.parts[1].group.empty());
    assert(loadedProject.prefabs.empty());
    nlohmann::json badMaterial = legacyProject;
    badMaterial["parts"][1]["material"] = "Glass";
    assert(!StudioProject::FromJson(badMaterial, loadedProject, error));

    project = CreateDefaultStudioProject();
    project.script = "material(\"Part\", \"Neon\")\ntexture(\"Part\", \"Bricks\")";
    result = RunKlyroScript(project);
    assert(result.ok);
    assert(project.parts[1].material == "Neon");
    assert(project.parts[1].texture == "Bricks");
    project.script = "material(\"Part\", \"Glass\")";
    result = RunKlyroScript(project);
    assert(!result.ok);

    // Player events, repeating timers, and gameplay commands.
    project = CreateDefaultStudioProject();
    project.script =
        "function(\"join\")\n"
        "giveCoins(5)\n"
        "setTeam(\"Red\")\n"
        "print(\"hi\")\n"
        "end()\n"
        "function(\"loop\")\n"
        "giveCoins(1)\n"
        "end()\n"
        "function(\"use\")\n"
        "giveCoins(10)\n"
        "setHealth(40)\n"
        "teleport(1, 2, 3)\n"
        "print(\"used\")\n"
        "end()\n"
        "function(\"finish\")\n"
        "endRound()\n"
        "end()\n"
        "onJoin(\"join\")\n"
        "onLeave(\"join\")\n"
        "every(0.5, \"loop\")\n"
        "onUse(\"Part\", \"use\")\n"
        "onClick(\"Part\", \"use\")\n";
    KlyroScriptRuntime eventRuntime;
    result = RunKlyroScript(project, &eventRuntime);
    assert(result.ok);
    assert(eventRuntime.joinFunctions.size() == 1);
    assert(eventRuntime.leaveFunctions.size() == 1);
    assert(eventRuntime.loops.size() == 1);
    assert(eventRuntime.loops[0].intervalSeconds == 0.5f);
    assert(eventRuntime.loops[0].remainingSeconds == 0.5f);
    assert(eventRuntime.useEvents.size() == 2);
    assert(eventRuntime.timers.empty());

    result = RunKlyroScriptFunction(project, eventRuntime, "join");
    assert(result.ok);
    assert(result.output == "hi");
    assert(result.coinsDelta == 5);
    assert(result.hasTeam && result.team == "Red");
    assert(!result.hasHealth && !result.hasTeleport && !result.roundEnded);

    result = RunKlyroScriptFunction(project, eventRuntime, "use");
    assert(result.ok);
    assert(result.output == "used");
    assert(result.coinsDelta == 10);
    assert(result.hasHealth && result.health == 40);
    assert(result.hasTeleport);
    assert(result.teleport.x == 1.0f && result.teleport.y == 2.0f &&
           result.teleport.z == 3.0f);
    assert(!result.roundEnded);

    result = RunKlyroScriptFunction(project, eventRuntime, "finish");
    assert(result.ok && result.roundEnded);

    project = CreateDefaultStudioProject();
    project.script =
        "function(\"f\")\nend()\nevery(0.05, \"f\")";
    result = RunKlyroScript(project);
    assert(!result.ok);
    project.script =
        "function(\"f\")\nonClick(\"Missing\", \"f\")\nend()\n"
        "onClick(\"Missing\", \"f\")";
    result = RunKlyroScript(project);
    assert(!result.ok);
    project.script =
        "function(\"f\")\nsetHealth(101)\nend()\nonUse(\"Part\", \"f\")";
    result = RunKlyroScript(project);
    assert(result.ok);
    KlyroScriptRuntime badRuntime;
    result = RunKlyroScript(project, &badRuntime);
    assert(result.ok);
    result = RunKlyroScriptFunction(project, badRuntime, "f");
    assert(!result.ok);
}
