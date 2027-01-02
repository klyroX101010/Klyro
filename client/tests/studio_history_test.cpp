#include "Studio/StudioHistory.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

int main()
{
    StudioProject project;
    project.parts.push_back({
        "Block", {0.0f, 1.0f, 0.0f}, {2.0f, 2.0f, 2.0f},
        glm::vec3(0.0f), {0.25f, 0.62f, 0.9f}, "Part", 0,
        "Plastic", "None", "Group1",
    });
    project.parts.push_back({
        "Post", {4.0f, 1.0f, 0.0f}, {1.0f, 2.0f, 1.0f},
        glm::vec3(0.0f), {0.8f, 0.4f, 0.2f}, "Part", 0,
        "Metal", "Checker", "Group1",
    });
    project.parts.push_back({
        "Loose", {0.0f, 1.0f, 4.0f}, {1.0f, 1.0f, 1.0f},
        glm::vec3(0.0f), {0.2f, 0.8f, 0.3f}, "Part", 0,
        "Neon", "Stripes", "",
    });

    StudioHistory history;
    history.Record(project);
    project.parts[0].position.x = 5.0f;
    assert(history.Undo(project));
    assert(project.parts[0].position.x == 0.0f);
    assert(history.Redo(project));
    assert(project.parts[0].position.x == 5.0f);

    // Single copy/paste still works.
    assert(history.Copy(project, 2));
    assert(history.CanPaste(project));
    history.Record(project);
    std::vector<int> pasted = history.Paste(project);
    assert(pasted.size() == 1);
    assert(pasted[0] == 3);
    assert(project.parts[3].name == "Loose_copy");
    assert(project.parts[3].position.x == 0.5f);
    assert(project.parts[3].position.z == 4.0f);
    assert(project.parts[3].group.empty());
    assert(history.Undo(project));
    assert(project.parts.size() == 3);
    assert(history.Redo(project));
    assert(project.parts.size() == 4);

    // Multi-select copy/paste keeps relative layout and gives the copied group
    // a new name.
    history.Reset();
    project.parts.resize(3);
    project.parts[0].position.x = 0.0f;
    assert(history.Copy(project, std::vector<int>{0, 1}));
    history.Record(project);
    pasted = history.Paste(project);
    assert(pasted.size() == 2);
    assert(pasted[0] == 3 && pasted[1] == 4);
    assert(project.parts[3].name == "Block_copy");
    assert(project.parts[4].name == "Post_copy");
    assert(project.parts[3].position.x == 0.5f);
    assert(project.parts[4].position.x == 4.5f);
    assert(project.parts[3].position.y == project.parts[0].position.y);
    assert(project.parts[4].position.z == project.parts[1].position.z);
    assert(project.parts[3].group == "Group1_copy");
    assert(project.parts[4].group == "Group1_copy");
    assert(project.parts[3].material == "Plastic");
    assert(project.parts[4].texture == "Checker");
    assert(history.Undo(project));
    assert(project.parts.size() == 3);

    // Prefabs are part of undo/redo snapshots.
    StudioPrefab prefab;
    prefab.name = "Tower";
    prefab.parts.push_back(project.parts[0]);
    history.Record(project);
    project.prefabs.push_back(prefab);
    assert(project.prefabs.size() == 1);
    assert(history.Undo(project));
    assert(project.prefabs.empty());
    assert(history.Redo(project));
    assert(project.prefabs.size() == 1 && project.prefabs[0].name == "Tower");

    history.Reset();
    project.terrain.enabled = false;
    project.terrain.heights[0] = 0.0f;
    project.meshes.clear();
    history.Record(project);
    project.terrain.enabled = true;
    project.terrain.heights[0] = 3.0f;
    StudioMeshAsset mesh;
    mesh.name = "Imported";
    project.meshes.push_back(mesh);
    assert(history.Undo(project));
    assert(!project.terrain.enabled);
    assert(project.terrain.heights[0] == 0.0f);
    assert(project.meshes.empty());
    assert(history.Redo(project));
    assert(project.terrain.enabled);
    assert(project.terrain.heights[0] == 3.0f);
    assert(project.meshes.size() == 1 && project.meshes[0].name == "Imported");
}
