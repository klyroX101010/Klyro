#pragma once

#include "StudioProject.h"

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

class StudioHistory
{
public:
    static constexpr size_t MaxSnapshots = 100;
    static constexpr size_t MaxParts = 256;
    static constexpr size_t MaxSnapshotBytes = 32 * 1024 * 1024;

    void Reset()
    {
        m_Undo.clear();
        m_Redo.clear();
    }

    void Record(const StudioProject& project)
    {
        if (m_Undo.size() == MaxSnapshots)
            m_Undo.erase(m_Undo.begin());
        m_Undo.push_back(MakeSnapshot(project));
        m_Redo.clear();
        Trim(m_Undo);
    }

    bool Undo(StudioProject& project)
    {
        if (m_Undo.empty())
            return false;
        m_Redo.push_back(MakeSnapshot(project));
        Trim(m_Redo);
        project.parts = std::move(m_Undo.back().parts);
        project.prefabs = std::move(m_Undo.back().prefabs);
        project.terrain = std::move(m_Undo.back().terrain);
        project.meshes = std::move(m_Undo.back().meshes);
        m_Undo.pop_back();
        return true;
    }

    bool Redo(StudioProject& project)
    {
        if (m_Redo.empty())
            return false;
        m_Undo.push_back(MakeSnapshot(project));
        Trim(m_Undo);
        project.parts = std::move(m_Redo.back().parts);
        project.prefabs = std::move(m_Redo.back().prefabs);
        project.terrain = std::move(m_Redo.back().terrain);
        project.meshes = std::move(m_Redo.back().meshes);
        m_Redo.pop_back();
        return true;
    }

    bool Copy(const StudioProject& project, int selected)
    {
        return Copy(project, std::vector<int>{selected});
    }

    bool Copy(const StudioProject& project, const std::vector<int>& selected)
    {
        std::vector<StudioPart> copied;
        std::vector<int> sorted = selected;
        std::sort(sorted.begin(), sorted.end());
        sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
        for (int index : sorted)
        {
            if (index < 0 || static_cast<size_t>(index) >= project.parts.size())
                continue;
            copied.push_back(project.parts[static_cast<size_t>(index)]);
            if (copied.size() >= MaxParts)
                break;
        }
        if (copied.empty())
            return false;
        m_Clipboard = std::move(copied);
        return true;
    }

    bool CanPaste(const StudioProject& project) const
    {
        return !m_Clipboard.empty() &&
               project.parts.size() + m_Clipboard.size() <= MaxParts;
    }

    size_t ClipboardSize() const { return m_Clipboard.size(); }

    // Pastes the clipboard and returns the new part indices.
    std::vector<int> Paste(StudioProject& project)
    {
        std::vector<int> inserted;
        if (!CanPaste(project))
            return inserted;

        std::map<std::string, std::string> copiedGroups;
        auto groupInUse = [&](const std::string& name)
        {
            if (std::any_of(project.parts.begin(), project.parts.end(),
                            [&](const StudioPart& part) { return part.group == name; }))
                return true;
            for (const auto& [oldName, newName] : copiedGroups)
            {
                (void)oldName;
                if (newName == name)
                    return true;
            }
            return false;
        };
        auto copiedGroupName = [&](const std::string& group) -> std::string
        {
            if (group.empty())
                return std::string();
            const auto found = copiedGroups.find(group);
            if (found != copiedGroups.end())
                return found->second;
            const std::string base = group.substr(0, 40) + "_copy";
            std::string candidate = base.substr(0, 48);
            int suffix = 2;
            while (groupInUse(candidate))
            {
                const std::string ending = "_" + std::to_string(suffix++);
                candidate = base.substr(0, 48 - ending.size()) + ending;
            }
            copiedGroups.emplace(group, candidate);
            return candidate;
        };

        for (const StudioPart& source : m_Clipboard)
        {
            if (project.parts.size() >= MaxParts)
                break;
            StudioPart copy = source;
            const std::string base = copy.name.substr(0, 40) + "_copy";
            copy.name = base.substr(0, 48);
            int suffix = 2;
            while (std::any_of(project.parts.begin(), project.parts.end(),
                               [&](const StudioPart& part) { return part.name == copy.name; }))
            {
                const std::string ending = "_" + std::to_string(suffix++);
                copy.name = base.substr(0, 48 - ending.size()) + ending;
            }
            copy.position.x = std::min(copy.position.x + 0.5f, 10000.0f);
            copy.group = copiedGroupName(source.group);
            project.parts.push_back(std::move(copy));
            inserted.push_back(static_cast<int>(project.parts.size()) - 1);
        }
        return inserted;
    }

private:
    struct Snapshot
    {
        std::vector<StudioPart> parts;
        std::vector<StudioPrefab> prefabs;
        StudioTerrain terrain;
        std::vector<StudioMeshAsset> meshes;
    };

    static Snapshot MakeSnapshot(const StudioProject& project)
    {
        return {project.parts, project.prefabs, project.terrain, project.meshes};
    }

    static size_t SnapshotBytes(const Snapshot& snapshot)
    {
        size_t bytes = sizeof(Snapshot);
        for (const StudioMeshAsset& asset : snapshot.meshes)
            bytes += asset.assetId.size() + asset.name.size() +
                     asset.sourceFormat.size() + asset.mimeType.size() +
                     asset.payloadEncoding.size() + asset.sha256.size() +
                     asset.payload.size();
        return bytes;
    }

    static void Trim(std::vector<Snapshot>& snapshots)
    {
        size_t bytes = 0;
        for (const Snapshot& snapshot : snapshots)
            bytes += SnapshotBytes(snapshot);
        while (!snapshots.empty() &&
               (snapshots.size() > MaxSnapshots || bytes > MaxSnapshotBytes))
        {
            bytes -= SnapshotBytes(snapshots.front());
            snapshots.erase(snapshots.begin());
        }
    }

    std::vector<Snapshot> m_Undo;
    std::vector<Snapshot> m_Redo;
    std::vector<StudioPart> m_Clipboard;
};
