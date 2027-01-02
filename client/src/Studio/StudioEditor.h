#pragma once
// Full-screen 3D studio. Include after Window, Hud, Camera and StudioProject.
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "StudioGeometry.h"
#include "StudioHistory.h"
#include "StudioPlugin.h"
#include "../UI/UiKit.h"

struct StudioEditor
{
    enum class Action
    {
        None, Save, SaveAndExit, Load, Publish, Share, Team, History, ReloadCloud,
        TogglePartLock, InviteEditor, InviteViewer, RestoreVersion, PlayTest, Exit,
        AssetLibrary, PublishAsset, LoadAsset
    };
    bool active = false;
    Camera camera;
    StudioProject saved;                 // restored by "Leave without saving"
    int selected = -1;                   // primary selected part (kept for the old Studio page)
    bool partLockHeld = false;
    long long selectedVersionId = 0;
    std::string teamUsername;

    void SetCollaborationState(nlohmann::json state)
    {
        collaborationState = state.is_object()
            ? std::move(state) : nlohmann::json::object();
    }

    void ShowHistory(nlohmann::json versions)
    {
        historyVersions = versions.is_array()
            ? std::move(versions) : nlohmann::json::array();
        historyScroll = 0;
        popup = 10;
        popupShown = true;
    }

    void ShowTeam()
    {
        teamUsername.clear();
        popup = 6;
        popupShown = true;
    }

    void MarkSaved(const StudioProject& p) { saved = p; }
    void MarkLoaded(const StudioProject& p)
    {
        saved = p;
        history.Reset();
        dragHistoryRecorded = false;
        terrainEditing = false;
        ClearSelection();
        first = 0;
        prefabScroll = 0;
        selectedAnimation = 0;
        selectedGui = -1;
        playhead = 0.0f;
        previewPlaying = false;
        notice.clear();
        noticeTimer = 0.0f;
    }
    int FakePlayerCount() const { return fakePlayerCount; }

    void RecordScriptProfile(float milliseconds, bool succeeded,
                             const std::string& scope = "Startup script")
    {
        if (!std::isfinite(milliseconds) || milliseconds < 0.0f)
            return;
        scriptLastMilliseconds = milliseconds;
        scriptLastScope = scope;
        ++scriptRuns;
        if (!succeeded)
            ++scriptFailures;
        auto entry = std::find_if(scriptProfiles.begin(), scriptProfiles.end(),
            [&](const ScriptProfileEntry& value) { return value.scope == scope; });
        if (entry == scriptProfiles.end() && scriptProfiles.size() < 32)
        {
            scriptProfiles.push_back({scope});
            entry = scriptProfiles.end() - 1;
        }
        if (entry != scriptProfiles.end())
        {
            entry->lastMilliseconds = milliseconds;
            entry->totalMilliseconds += milliseconds;
            entry->peakMilliseconds =
                std::max(entry->peakMilliseconds, milliseconds);
            ++entry->runs;
        }
    }

    StudioPart PreviewPart(const StudioProject& project,
                           const StudioPart& part) const
    {
        if (workspace != 1 || selectedAnimation < 0 ||
            selectedAnimation >= static_cast<int>(project.animations.size()))
            return part;
        const StudioAnimation& animation =
            project.animations[static_cast<size_t>(selectedAnimation)];
        for (const StudioAnimationTrack& track : animation.tracks)
        {
            if (track.partName != part.name || track.keyframes.empty())
                continue;
            const StudioKeyframe frame =
                SampleStudioAnimation(animation, track, playhead);
            StudioPart preview = part;
            preview.position = frame.position;
            preview.rotation = frame.rotation;
            preview.size = frame.size;
            return preview;
        }
        return part;
    }
    void SetAssetLibraryAssets(const nlohmann::json& assets)
    {
        libraryAssets = assets.is_array() ? assets : nlohmann::json::array();
    }
    long long RequestedAssetId() const { return requestedAssetId; }
    void ReportNotice(const std::string& text) { SetNotice(text); }
    void ClearSelection()
    {
        selection.clear();
        selected = -1;
        drag = -1;
    }

    static glm::mat4 Rotation(const glm::vec3& r)
    {
        glm::mat4 m(1.0f);
        m = glm::rotate(m, glm::radians(r.x), {1, 0, 0});
        m = glm::rotate(m, glm::radians(r.y), {0, 1, 0});
        return glm::rotate(m, glm::radians(r.z), {0, 0, 1});
    }

    Action Frame(Window& window, Hud& hud, StudioProject& project, const std::string& status,
                 float dt, float scroll, glm::vec2 look, bool pressed,
                 const std::function<void(const Camera&)>& drawScene,
                 long long currentUserId)
    {
        if (!active)
        {
            active = true; saved = project; ClearSelection(); popup = 0; drag = -1;
            first = 0; prefabScroll = 0;
            history.Reset();
            dragHistoryRecorded = false;
            terrainEditing = false;
            notice.clear(); noticeTimer = 0.0f;
            RefreshPlugins();
            camera.position = {8, 8, 12}; camera.yaw = -124; camera.pitch = -28;
        }
        noticeTimer = std::max(0.0f, noticeTimer - dt);
        if (noticeTimer <= 0.0f)
            notice.clear();
        if (popup == 6)
        {
            for (unsigned char character : window.ConsumeTypedText())
            {
                if (teamUsername.size() < 32 &&
                    ((character >= 'a' && character <= 'z') ||
                     (character >= 'A' && character <= 'Z') ||
                     (character >= '0' && character <= '9') ||
                     character == '_' || character == '-'))
                    teamUsername.push_back(static_cast<char>(character));
            }
            const bool backspace = window.IsKeyDown(GLFW_KEY_BACKSPACE);
            if (backspace && !teamBackspaceWasDown && !teamUsername.empty())
                teamUsername.pop_back();
            teamBackspaceWasDown = backspace;
            if (window.IsKeyDown(GLFW_KEY_ESCAPE))
                popup = 0;
        }
        if (workspace == 1 && previewPlaying &&
            selectedAnimation >= 0 &&
            selectedAnimation < static_cast<int>(project.animations.size()))
        {
            const StudioAnimation& animation =
                project.animations[static_cast<size_t>(selectedAnimation)];
            playhead += std::max(0.0f, dt);
            if (animation.loop && animation.durationSeconds > 0.0f)
                playhead = std::fmod(playhead, animation.durationSeconds);
            else if (playhead >= animation.durationSeconds)
            {
                playhead = animation.durationSeconds;
                previewPlaying = false;
            }
        }

        const float w = static_cast<float>(window.GetWidth());
        const float h = static_cast<float>(std::max(1, window.GetHeight()));
        ui = h / 720.0f;
#ifdef _WIN32
        const float chromeHeight = 38.0f * ui;
#else
        const float chromeHeight = 0.0f;
#endif
        mouse = window.GetMousePosition();
        click = pressed;
        const float top = chromeHeight + 50 * ui, left = 170 * ui, right = 270 * ui;
        const bool inView = mouse.x > left && mouse.x < w - right && mouse.y > top;
        auto count = [&] { return static_cast<int>(project.parts.size()); };
        NormalizeSelection(project);
        ImportDroppedFiles(window, project);

        const bool controlDown =
            window.IsKeyDown(GLFW_KEY_LEFT_CONTROL) ||
            window.IsKeyDown(GLFW_KEY_RIGHT_CONTROL);
        const bool shiftDown =
            window.IsKeyDown(GLFW_KEY_LEFT_SHIFT) ||
            window.IsKeyDown(GLFW_KEY_RIGHT_SHIFT);
        const bool additiveSelect = controlDown || shiftDown;

        auto addObject = [&](const std::string& kind)
        {
            if (count() >= 256)
            {
                SetNotice("The project has the maximum of 256 parts");
                return;
            }
            history.Record(project);
            int suffix = 1;
            std::string name;
            do name = kind + std::to_string(suffix++);
            while (std::any_of(project.parts.begin(), project.parts.end(),
                               [&](const StudioPart& part) { return part.name == name; }));

            glm::vec3 at = camera.position + camera.Forward() * 10.0f;
            at.x = Snap(at.x);
            at.z = Snap(at.z);
            StudioPart part;
            part.name = std::move(name);
            part.position = {at.x, std::max(1.0f, at.y), at.z};
            part.size = glm::vec3(2.0f);
            part.kind = kind;
            if (kind == "Hazard")
            {
                part.color = {0.9f, 0.18f, 0.15f};
                part.damage = 25;
            }
            else if (kind == "Spawn")
            {
                part.color = {0.2f, 0.75f, 0.38f};
            }
            project.parts.push_back(std::move(part));
            selection = {count() - 1};
            selected = count() - 1;
            drag = -1;
        };

        const bool undoDown = controlDown && window.IsKeyDown(GLFW_KEY_Z);
        const bool redoDown = controlDown && window.IsKeyDown(GLFW_KEY_Y);
        const bool copyDown = controlDown && window.IsKeyDown(GLFW_KEY_C);
        const bool pasteDown = controlDown && window.IsKeyDown(GLFW_KEY_V);
        if (undoDown && !undoWasDown)
        {
            if (history.Undo(project))
            {
                terrainEditing = terrainEditing && project.terrain.enabled;
                ClearSelection();
                SetNotice("Undo");
            }
        }
        if (redoDown && !redoWasDown)
        {
            if (history.Redo(project))
            {
                terrainEditing = terrainEditing && project.terrain.enabled;
                ClearSelection();
                SetNotice("Redo");
            }
        }
        if (copyDown && !copyWasDown)
        {
            if (CopySelection(project))
                SetNotice("Copied selection");
        }
        if (pasteDown && !pasteWasDown && history.CanPaste(project))
            PasteClipboard(project);
        undoWasDown = undoDown;
        redoWasDown = redoDown;
        copyWasDown = copyDown;
        pasteWasDown = pasteDown;

        // Camera: hold right mouse to look, WASD to fly, E/Q for up/down
        const bool looking = !popup && window.IsMouseButtonDown(GLFW_MOUSE_BUTTON_RIGHT);
        if (looking != wasLooking) window.SetCursorCaptured(looking);
        wasLooking = looking;
        if (looking) camera.Rotate(look.x, look.y);
        if (!popup)
        {
            const glm::vec3 f = camera.Forward();
            const glm::vec3 s = glm::normalize(glm::cross(f, glm::vec3(0, 1, 0)));
            const float speed = (window.IsKeyDown(GLFW_KEY_LEFT_SHIFT) ? 30.0f : 10.0f) * dt;
            auto key = [&](int k) { return window.IsKeyDown(k) ? speed : 0.0f; };
            camera.position += f * (key(GLFW_KEY_W) - key(GLFW_KEY_S)) +
                               s * (key(GLFW_KEY_D) - key(GLFW_KEY_A));
            camera.position.y += key(GLFW_KEY_E) - key(GLFW_KEY_Q);
            if (window.IsKeyDown(GLFW_KEY_1)) mode = 0;
            if (window.IsKeyDown(GLFW_KEY_2)) mode = 1;
            if (window.IsKeyDown(GLFW_KEY_3)) mode = 2;
        }

        drawScene(camera);
        vp = camera.GetProjection(w / h) * camera.GetView();
        screen = {w, h};
        hud.Begin(static_cast<int>(w), static_cast<int>(h));

        // ---- Gizmo: arrows (move) or rings (rotate) ----
        bool usedClick = false;
        if (workspace == 2)
            drag = -1;
        if (!window.IsMouseButtonDown(GLFW_MOUSE_BUTTON_LEFT) || popup) drag = -1;
        if (workspace != 2 && selected >= 0 && selected < count() && mode > 0)
        {
            StudioPart& p = project.parts[selected];
            const float len = std::max(1.0f, glm::length(camera.position - p.position) * 0.15f);
            const glm::vec3 colors[3] = {{1, .25f, .25f}, {.3f, 1, .3f}, {.3f, .5f, 1}};
            const glm::mat4 rx = Rotation({p.rotation.x, 0, 0});
            const glm::mat4 rxy = Rotation({p.rotation.x, p.rotation.y, 0});
            // Each ring turns around the same axis its rotation value uses
            const glm::vec3 spin[3] = {{1, 0, 0}, glm::vec3(rx[1]), glm::vec3(rxy[2])};
            glm::vec2 centre;
            const bool visible = Project(p.position, centre);
            for (int a = 0; a < 3 && visible; ++a)
            {
                glm::vec3 axis(0); axis[a] = 1;
                float nearest = 1e9f;
                glm::vec2 end(0);
                if (mode == 1)
                {
                    if (Project(p.position + axis * len, end))
                    {
                        nearest = Line(hud, centre, end, colors[a]);
                        hud.Rect(end.x - 7 * ui, end.y - 7 * ui, 14 * ui, 14 * ui, colors[a]);
                    }
                }
                else
                {
                    const glm::vec3 n = spin[a];
                    const glm::vec3 u = glm::normalize(glm::cross(n,
                        std::abs(n.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0)));
                    const glm::vec3 v = glm::cross(n, u);
                    const float radius = len + glm::length(p.size) * 0.25f;
                    glm::vec2 a2, b2;
                    for (int i = 0; i < 48; ++i)
                    {
                        const float t0 = i * 0.1309f, t1 = (i + 1) * 0.1309f;
                        if (Project(p.position + (u * std::cos(t0) + v * std::sin(t0)) * radius, a2) &&
                            Project(p.position + (u * std::cos(t1) + v * std::sin(t1)) * radius, b2))
                            nearest = std::min(nearest, Line(hud, a2, b2, colors[a]));
                    }
                }
                if (click && !popup && inView && !usedClick && nearest < 9 * ui)
                {
                    drag = a; usedClick = true;
                    dragHistoryRecorded = false;
                    startMouse = mouse;
                    startValue = mode == 1 ? p.position[a] : p.rotation[a];
                    dragIndices = SelectedSorted(project);
                    if (dragIndices.empty())
                        dragIndices.push_back(selected);
                    dragStartPositions.clear();
                    dragStartRotations.clear();
                    dragPivot = glm::vec3(0.0f);
                    for (int index : dragIndices)
                    {
                        if (index < 0 || index >= count())
                            continue;
                        dragStartPositions.push_back(project.parts[index].position);
                        dragStartRotations.push_back(project.parts[index].rotation);
                        dragPivot += project.parts[index].position;
                    }
                    if (!dragStartPositions.empty())
                        dragPivot /= static_cast<float>(dragStartPositions.size());
                    screenAxis = (end - centre) / len;   // pixels per world unit
                    startAngle = std::atan2(mouse.y - centre.y, mouse.x - centre.x);
                    turnSign = glm::dot(spin[a], camera.position - p.position) > 0 ? -1.0f : 1.0f;
                }
            }
            if (drag >= 0 && mode == 1 && glm::dot(screenAxis, screenAxis) > 1)
            {
                float value = startValue + glm::dot(mouse - startMouse, screenAxis) /
                    glm::dot(screenAxis, screenAxis);
                if (snapSize > 0.0f)
                    value = Snap(value);
                value = std::clamp(value, -10000.0f, 10000.0f);
                const float delta = value - startValue;
                if (!dragIndices.empty() && delta != 0.0f)
                {
                    bool changed = false;
                    for (size_t k = 0; k < dragIndices.size(); ++k)
                    {
                        const int index = dragIndices[k];
                        if (index < 0 || index >= count())
                            continue;
                        const float targetValue = std::clamp(
                            dragStartPositions[k][drag] + delta, -10000.0f, 10000.0f);
                        if (project.parts[index].position[drag] != targetValue)
                        {
                            changed = true;
                            break;
                        }
                    }
                    if (changed)
                    {
                        if (!dragHistoryRecorded)
                        {
                            history.Record(project);
                            dragHistoryRecorded = true;
                        }
                        for (size_t k = 0; k < dragIndices.size(); ++k)
                        {
                            const int index = dragIndices[k];
                            if (index < 0 || index >= count())
                                continue;
                            project.parts[index].position[drag] = std::clamp(
                                dragStartPositions[k][drag] + delta, -10000.0f, 10000.0f);
                        }
                    }
                }
            }
            if (drag >= 0 && mode == 2 && !dragIndices.empty())
            {
                const float deltaDegrees = turnSign * glm::degrees(
                    std::atan2(mouse.y - centre.y, mouse.x - centre.x) - startAngle);
                if (deltaDegrees != 0.0f)
                {
                    const glm::vec3 spinAxis = glm::normalize(spin[drag]);
                    const glm::mat3 rotation = glm::mat3(
                        glm::rotate(glm::mat4(1.0f), glm::radians(deltaDegrees), spinAxis));
                    const bool grouped = dragIndices.size() > 1;
                    auto rotatedPosition = [&](size_t k)
                    {
                        if (!grouped)
                            return dragStartPositions[k];
                        return dragPivot + rotation * (dragStartPositions[k] - dragPivot);
                    };
                    bool changed = false;
                    for (size_t k = 0; k < dragIndices.size(); ++k)
                    {
                        const int index = dragIndices[k];
                        if (index < 0 || index >= count())
                            continue;
                        const float targetRotation = std::fmod(
                            dragStartRotations[k][drag] + deltaDegrees, 360.0f);
                        const glm::vec3 targetPosition = rotatedPosition(k);
                        if (project.parts[index].rotation[drag] != targetRotation ||
                            (grouped && glm::length(project.parts[index].position - targetPosition) > 0.0001f))
                        {
                            changed = true;
                            break;
                        }
                    }
                    if (changed)
                    {
                        if (!dragHistoryRecorded)
                        {
                            history.Record(project);
                            dragHistoryRecorded = true;
                        }
                        for (size_t k = 0; k < dragIndices.size(); ++k)
                        {
                            const int index = dragIndices[k];
                            if (index < 0 || index >= count())
                                continue;
                            project.parts[index].rotation[drag] = std::fmod(
                                dragStartRotations[k][drag] + deltaDegrees, 360.0f);
                            if (grouped)
                            {
                                glm::vec3 next = rotatedPosition(k);
                                next.x = std::clamp(next.x, -10000.0f, 10000.0f);
                                next.y = std::clamp(next.y, -10000.0f, 10000.0f);
                                next.z = std::clamp(next.z, -10000.0f, 10000.0f);
                                project.parts[index].position = next;
                            }
                        }
                    }
                }
            }
        }

        // ---- Click a part in the 3D view ----
        if (click && !popup && workspace != 2 && inView && !usedClick &&
            !looking && !terrainEditing)
        {
            const glm::vec4 farPoint = glm::inverse(vp) *
                glm::vec4(mouse.x / w * 2 - 1, 1 - mouse.y / h * 2, 1, 1);
            const glm::vec3 dir = glm::normalize(glm::vec3(farPoint) / farPoint.w - camera.position);
            float best = 1e9f;
            int picked = -1;
            for (int i = 0; i < count(); ++i)
            {
                const StudioPart& p = project.parts[i];
                const glm::mat4 inv = glm::inverse(Rotation(p.rotation));
                const glm::vec3 o(inv * glm::vec4(camera.position - p.position, 0));
                const glm::vec3 d(inv * glm::vec4(dir, 0));
                const glm::vec3 t0 = (-p.size * 0.5f - o) / d, t1 = (p.size * 0.5f - o) / d;
                const glm::vec3 lo = glm::min(t0, t1), hi = glm::max(t0, t1);
                const float in = std::max({lo.x, lo.y, lo.z, 0.0f});
                if (in <= std::min({hi.x, hi.y, hi.z}) && in < best) { best = in; picked = i; }
            }
            if (picked >= 0)
                SelectPart(picked, additiveSelect, project);
            else if (!additiveSelect)
                ClearSelection();
        }
        if (click && !popup && inView && !usedClick && !looking &&
            terrainEditing && project.terrain.enabled)
        {
            const glm::vec4 farPoint = glm::inverse(vp) *
                glm::vec4(mouse.x / w * 2 - 1, 1 - mouse.y / h * 2, 1, 1);
            const glm::vec3 direction = glm::normalize(
                glm::vec3(farPoint) / farPoint.w - camera.position);
            if (std::abs(direction.y) > 0.0001f)
            {
                const float distance = -camera.position.y / direction.y;
                if (distance > 0.0f)
                {
                    const glm::vec3 point = camera.position + direction * distance;
                    if (std::abs(point.x) <= 16.0f && std::abs(point.z) <= 16.0f)
                    {
                        history.Record(project);
                        ApplyStudioTerrainBrush(project.terrain, terrainBrush,
                            point.x, point.z, 1.5f, 2.5f, terrainPaint);
                        SetNotice(terrainBrush == StudioTerrainBrush::Paint
                            ? "Painted terrain" : "Sculpted terrain");
                    }
                }
            }
        }

        // ---- Panels ----
        Action action = Action::None;
        // Deep navy panels with soft 1 px edges, matching the rest of the client.
        hud.Rect(0, 0, w, top, ui::topbar);
        hud.Rect(0, top, left, h - top, ui::sidebar);
        hud.Rect(w - right, top, right, h - top, ui::sidebar);
        hud.Rect(0, top - 1 * ui, w, 1 * ui, ui::borderSoft);
        hud.Rect(left - 1 * ui, top, 1 * ui, h - top, ui::borderSoft);
        hud.Rect(w - right, top, 1 * ui, h - top, ui::borderSoft);

        const float toolbarY = chromeHeight + 9 * ui;
        const float barWidth = 70 * ui;
        const float barStep = 71 * ui;
        auto bar = [&](int i, const char* label)
        { return !popup && Button(hud, 8 * ui + i * barStep, toolbarY, barWidth, 32 * ui, label); };
        if (bar(0, "Add part")) addObject("Part");
        const bool del = window.IsKeyDown(GLFW_KEY_DELETE);
        if ((bar(1, "Delete") || (del && !delWasDown && !popup)))
            DeleteSelection(project);
        delWasDown = del;
        if (bar(2, "Duplicate")) DuplicateSelection(project);
        if (bar(3, "Group")) GroupSelection(project, true);
        if (bar(4, "Ungroup")) GroupSelection(project, false);
        if (bar(5, "Save prefab")) SavePrefab(project);
        if (bar(6, "Save project")) action = Action::Save;
        if (bar(7, "Load local")) action = Action::Load;
        if (bar(8, "Publish")) popup = 1;
        if (bar(9, "Play test")) action = Action::PlayTest;
        if (8 * ui + 10 * barStep + barWidth < w - right && bar(10, "Copy link"))
            action = Action::Share;
        if (8 * ui + 11 * barStep + barWidth < w - right && bar(11, "Team"))
            action = Action::Team;
        if (8 * ui + 12 * barStep + barWidth < w - right && bar(12, "History"))
            action = Action::History;
        if (8 * ui + 13 * barStep + barWidth < w - right &&
            bar(13, "Reload cloud"))
            action = Action::ReloadCloud;
        if (!popup && Button(hud, w - 90 * ui, toolbarY, 82 * ui, 32 * ui, "Exit")) popup = 2;

        hud.DrawText("Toolbox", 14 * ui, top + 14 * ui, 16 * ui, ui::text);
        ui::Divider(hud, 12 * ui, top + 44 * ui, left - 24 * ui);
        hud.DrawText("Modes", 14 * ui, top + 60 * ui, 11 * ui, ui::muted);
        const char* modes[3] = {"Look around (1)", "Move (2)", "Rotate (3)"};
        for (int i = 0; i < 3; ++i)
            if (!popup && Button(hud, 12 * ui, top + (78 + i * 38) * ui, left - 24 * ui,
                                 32 * ui, modes[i], mode == i)) mode = i;
        hud.DrawText("Objects", 14 * ui, top + 202 * ui, 11 * ui, ui::muted);
        if (!popup && Button(hud, 12 * ui, top + 220 * ui, left - 24 * ui, 28 * ui,
                             "Add spawn point"))
            addObject("Spawn");
        if (!popup && Button(hud, 12 * ui, top + 252 * ui, left - 24 * ui, 28 * ui,
                             "Add hazard"))
            addObject("Hazard");
        if (!popup && Button(hud, 12 * ui, top + 284 * ui, left - 24 * ui, 28 * ui,
                             "Templates")) popup = 4;
        char snapLabel[32];
        if (snapSize <= 0.0f)
            std::snprintf(snapLabel, sizeof(snapLabel), "Grid snap: Off");
        else
            std::snprintf(snapLabel, sizeof(snapLabel), "Grid snap: %.1f", snapSize);
        if (!popup && Button(hud, 12 * ui, top + 316 * ui, left - 24 * ui, 28 * ui,
                             snapLabel, snapSize > 0.0f)) CycleSnap();
        if (!popup && Button(hud, 12 * ui, top + 348 * ui,
                             left - 24 * ui, 28 * ui, "Terrain tools"))
            popup = 5;

        const float tabsY = top + 376 * ui;
        const float tabWidth = (left - 28.0f * ui) * 0.5f;
        const char* workspaceLabels[4] = {"Scene", "Animation", "GUI", "Stats"};
        for (int i = 0; i < 4; ++i)
        {
            const float tabX = 12.0f * ui + (i % 2) * (tabWidth + 4.0f * ui);
            const float tabY = tabsY + (i / 2) * 26.0f * ui;
            if (!popup && Button(hud, tabX, tabY, tabWidth, 22.0f * ui,
                                 workspaceLabels[i], workspace == i))
            {
                workspace = i;
                if (workspace != 1)
                    previewPlaying = false;
            }
        }
        if (!popup && Button(hud, 12 * ui, top + 430 * ui, left - 24 * ui, 28 * ui,
                             "Asset library"))
        {
            popup = 7;
            action = Action::AssetLibrary;
        }

        if (!popup && Button(hud, 12.0f * ui, top + 462.0f * ui,
                             left - 24.0f * ui, 28.0f * ui, "Plugins"))
        {
            RefreshPlugins();
            popup = 8;
        }

        const float prefabHeaderY = top + 494 * ui;
        const float prefabListY = top + 512 * ui;
        const float prefabRowH = 24 * ui;
        const float prefabListBottom = h - 112 * ui;
        const int prefabRows = std::clamp(
            static_cast<int>((prefabListBottom - prefabListY) / std::max(1.0f, prefabRowH)),
            1, 6);
        if (workspace == 0 && !popup && scroll != 0.0f && mouse.x >= 0 && mouse.x <= left &&
            mouse.y >= prefabListY && mouse.y <= prefabListY + prefabRows * prefabRowH)
            prefabScroll += scroll > 0 ? -1 : 1;
        prefabScroll = std::clamp(prefabScroll, 0,
            std::max(0, static_cast<int>(project.prefabs.size()) - prefabRows));
        if (workspace == 0)
        {
            hud.DrawText("Prefabs", 14 * ui, prefabHeaderY, 11 * ui, ui::muted);
            if (project.prefabs.empty())
                hud.DrawText("Select parts and use Save prefab", 12 * ui,
                             prefabListY + 4 * ui, 10 * ui, ui::faint);
            for (int i = 0; i < prefabRows; ++i)
            {
                const int index = prefabScroll + i;
                if (index < 0 || index >= static_cast<int>(project.prefabs.size()))
                    break;
                if (RowButton(hud, 12 * ui, prefabListY + i * prefabRowH,
                              left - 24 * ui, prefabRowH - 4 * ui,
                              project.prefabs[static_cast<size_t>(index)].name,
                              false) && !popup)
                    InsertPrefab(project, index);
            }
        }
        else if (workspace == 1)
            DrawAnimationTools(hud, project, top);
        else if (workspace == 2)
            DrawGuiTools(window, hud, project, top, h, left);
        else
            DrawPerformanceTools(hud, project, top, h, left);
        if (workspace == 0)
        {
            hud.DrawText("Shift/Ctrl click: multi-select", 12 * ui,
                         h - 100 * ui, 10.5f * ui, ui::faint);
            hud.DrawText("Right mouse: look", 12 * ui,
                         h - 78 * ui, 10.5f * ui, ui::faint);
            hud.DrawText("WASD fly, Q/E down/up", 12 * ui,
                         h - 56 * ui, 10.5f * ui, ui::faint);
        }
        const std::string& shownStatus = noticeTimer > 0.0f ? notice : status;
        if (!shownStatus.empty())
            hud.DrawText(shownStatus.substr(0, 90), left + 12 * ui, h - 24 * ui, 12 * ui,
                         ui::textSoft);

        if (collaborationState.contains("presence") &&
            collaborationState["presence"].is_array())
        {
            static const glm::vec3 cursorColors[] = {
                {0.35f, 0.85f, 1.0f}, {1.0f, 0.62f, 0.25f},
                {0.75f, 0.55f, 1.0f}, {0.35f, 1.0f, 0.62f},
            };
            for (const nlohmann::json& editor : collaborationState["presence"])
            {
                if (!editor.is_object() ||
                    editor.value("userId", 0LL) == currentUserId)
                    continue;
                const nlohmann::json cursor = editor.value(
                    "cursor", nlohmann::json::object());
                if (!cursor.is_object() || !cursor.contains("x") ||
                    !cursor.contains("y") || !cursor.contains("z") ||
                    !cursor["x"].is_number() || !cursor["y"].is_number() ||
                    !cursor["z"].is_number())
                    continue;
                glm::vec2 point;
                const glm::vec3 world(
                    cursor["x"].get<float>(), cursor["y"].get<float>(),
                    cursor["z"].get<float>());
                if (!Project(world, point) || point.x < left || point.x > w - right ||
                    point.y < top || point.y > h)
                    continue;
                const auto colorIndex = static_cast<size_t>(
                    std::max(0LL, editor.value("userId", 0LL)) %
                    static_cast<long long>(std::size(cursorColors)));
                const glm::vec3 color = cursorColors[colorIndex];
                hud.Rect(point.x - 7 * ui, point.y - 1 * ui, 14 * ui, 2 * ui, color);
                hud.Rect(point.x - 1 * ui, point.y - 7 * ui, 2 * ui, 14 * ui, color);
                hud.DrawText(editor.value("displayName",
                                          editor.value("username", "Editor")),
                             point.x + 9 * ui, point.y + 5 * ui, 11 * ui, color);
            }
        }

        const float x = w - right + 12 * ui;
        hud.DrawText("Explorer", x, top + 14 * ui, 16 * ui, ui::text);
        ui::Divider(hud, x, top + 44 * ui, right - 24 * ui);
        if (mouse.x > w - right && mouse.y < top + 204 * ui && scroll != 0)
            first += scroll > 0 ? -1 : 1;
        first = std::clamp(first, 0, std::max(0, count() - 7));
        for (int i = first; i < count() && i < first + 7; ++i)
        {
            const StudioPart& part = project.parts[i];
            std::string label = part.group.empty()
                ? part.name
                : "[" + part.group + "] " + part.name;
            if (collaborationState.contains("locks") &&
                collaborationState["locks"].is_array())
            {
                for (const nlohmann::json& lock : collaborationState["locks"])
                {
                    if (lock.value("partName", "") == part.name)
                    {
                        label += " @" + lock.value("username", "editor");
                        break;
                    }
                }
            }
            if (RowButton(hud, x, top + (50 + (i - first) * 22) * ui, right - 24 * ui, 20 * ui,
                          label.substr(0, 34), IsSelected(i)) && !popup)
                SelectPart(i, additiveSelect, project);
        }

        float y = top + 214 * ui;
        hud.DrawText("Properties", x, y, 16 * ui, ui::text);
        ui::Divider(hud, x, y + 26 * ui, right - 24 * ui);
        y += 34 * ui;
        if (selected >= 0 && selected < count())
        {
            StudioPart& p = project.parts[selected];
            std::string header = selection.size() > 1
                ? std::to_string(selection.size()) + " parts selected"
                : p.kind;
            if (!p.group.empty())
                header += "  [" + p.group + "]";
            hud.DrawText(header.substr(0, 34), x, y, 11 * ui, ui::accent);
            y += 18 * ui;
            if (!popup && Button(hud, x, y, right - 24 * ui, 20 * ui,
                                 partLockHeld ? "Unlock selected part" : "Lock selected part",
                                 partLockHeld))
                action = Action::TogglePartLock;
            y += 23 * ui;
            struct Group { const char* title; int field; float step, lo, hi; };
            const Group groups[] = {{"Position", 0, .5f, -10000, 10000},
                                    {"Size", 1, .5f, 0.05f, 1000},
                                    {"Rotation", 2, 15, -360, 360},
                                    {"Color", 3, .1f, 0, 1}};
            auto valueOf = [](StudioPart& part, int field) -> glm::vec3&
            {
                if (field == 0) return part.position;
                if (field == 1) return part.size;
                if (field == 2) return part.rotation;
                return part.color;
            };
            for (const Group& g : groups)
            {
                hud.DrawText(g.title, x, y, 10.5f * ui, ui::muted);
                y += 15 * ui;
                for (int a = 0; a < 3; ++a, y += 17 * ui)
                {
                    char text[32];
                    const glm::vec3& primary = valueOf(p, g.field);
                    std::snprintf(text, sizeof(text), "%c  %.2f", "XYZ"[a], primary[a]);
                    hud.DrawText(text, x, y + 1 * ui, 12 * ui, ui::textSoft);
                    float change = 0;
                    if (Button(hud, x + 150 * ui, y, 46 * ui, 15 * ui, "-")) change = -g.step;
                    if (Button(hud, x + 200 * ui, y, 46 * ui, 15 * ui, "+")) change = g.step;
                    if (!popup && change != 0)
                    {
                        history.Record(project);
                        for (int index : SelectedSorted(project))
                        {
                            StudioPart& target = project.parts[static_cast<size_t>(index)];
                            glm::vec3& value = valueOf(target, g.field);
                            value[a] = std::clamp(value[a] + change, g.lo, g.hi);
                        }
                    }
                }
                y += 3 * ui;
            }
            if (p.kind == "Hazard")
            {
                hud.DrawText("Hazard damage: " + std::to_string(p.damage),
                             x, y, 12 * ui, ui::textSoft);
                float change = 0.0f;
                if (Button(hud, x + 150 * ui, y - 2 * ui, 46 * ui, 15 * ui, "-"))
                    change = -1.0f;
                if (Button(hud, x + 200 * ui, y - 2 * ui, 46 * ui, 15 * ui, "+"))
                    change = 1.0f;
                if (!popup && change != 0.0f)
                {
                    history.Record(project);
                    for (int index : SelectedSorted(project))
                    {
                        StudioPart& target = project.parts[static_cast<size_t>(index)];
                        if (target.kind == "Hazard")
                            target.damage = std::clamp(
                                target.damage + static_cast<int>(change), 1, 100);
                    }
                }
                y += 18 * ui;
            }
            if (!popup && Button(hud, x, y, right - 24 * ui, 20 * ui, "Material: " + p.material))
                CycleMaterial(project, 1);
            y += 23 * ui;
            if (!popup && Button(hud, x, y, right - 24 * ui, 20 * ui, "Texture: " + p.texture))
                CycleTexture(project, 1);
            y += 24 * ui;
            if (SelectedSorted(project).size() == 2)
            {
                const float buttonWidth = (right - 36 * ui) / 3.0f;
                if (Button(hud, x, y, buttonWidth, 22 * ui, "Union"))
                    ApplySolidOperation(project, StudioSolidOperation::Union);
                if (Button(hud, x + buttonWidth + 4 * ui, y, buttonWidth,
                           22 * ui, "Subtract"))
                    ApplySolidOperation(project, StudioSolidOperation::Subtract);
                if (Button(hud, x + 2 * (buttonWidth + 4 * ui), y, buttonWidth,
                           22 * ui, "Intersect"))
                    ApplySolidOperation(project, StudioSolidOperation::Intersect);
            }
        }
        else
        {
            hud.DrawText("Select a scene part", x, y + 8 * ui, 12 * ui, ui::muted);
        }

        if (workspace == 2)
        {
            const float canvasX = left + 14.0f * ui;
            const float canvasY = top + 40.0f * ui;
            const float canvasWidth = std::max(1.0f, w - left - right - 28.0f * ui);
            const float canvasHeight = std::max(1.0f, h - top - 76.0f * ui);
            hud.Rect(canvasX, canvasY, canvasWidth, canvasHeight,
                     glm::vec3(0.035f, 0.045f, 0.065f), 0.9f);
            hud.Rect(canvasX, canvasY, canvasWidth, 1.0f * ui, ui::borderSoft);
            hud.DrawText("Screen preview", canvasX + 8.0f * ui,
                         canvasY + 6.0f * ui, 10.0f * ui, ui::muted);

            if (click && !popup && !usedClick &&
                mouse.x >= canvasX && mouse.x <= canvasX + canvasWidth &&
                mouse.y >= canvasY && mouse.y <= canvasY + canvasHeight)
            {
                selectedGui = -1;
                for (int i = static_cast<int>(project.guiElements.size()) - 1; i >= 0; --i)
                {
                    const StudioRect rect = ResolveStudioGuiLayout(
                        project.guiElements[static_cast<size_t>(i)],
                        canvasWidth, canvasHeight);
                    if (mouse.x >= canvasX + rect.x &&
                        mouse.x <= canvasX + rect.x + rect.width &&
                        mouse.y >= canvasY + rect.y &&
                        mouse.y <= canvasY + rect.y + rect.height)
                    {
                        selectedGui = i;
                        break;
                    }
                }
            }

            for (size_t i = 0; i < project.guiElements.size(); ++i)
            {
                const StudioGuiElement& element = project.guiElements[i];
                const StudioRect rect = ResolveStudioGuiLayout(
                    element, canvasWidth, canvasHeight);
                const float elementX = canvasX + rect.x;
                const float elementY = canvasY + rect.y;
                const float visibleX = std::max(canvasX, elementX);
                const float visibleY = std::max(canvasY, elementY);
                const float visibleRight = std::min(
                    canvasX + canvasWidth, elementX + rect.width);
                const float visibleBottom = std::min(
                    canvasY + canvasHeight, elementY + rect.height);
                const float visibleWidth = visibleRight - visibleX;
                const float visibleHeight = visibleBottom - visibleY;
                if (visibleWidth <= 0.0f || visibleHeight <= 0.0f)
                    continue;
                if (element.type == "Text")
                    hud.DrawText(element.text.substr(0, static_cast<size_t>(
                                     std::max(1.0f, visibleWidth / (8.0f * ui)))),
                                 visibleX + 4.0f * ui, visibleY + 4.0f * ui,
                                 12.0f * ui, ui::text);
                else
                {
                    hud.Rect(visibleX, visibleY, visibleWidth, visibleHeight,
                             element.color, 0.86f,
                             element.type == "Button" ? 5.0f * ui : 0.0f);
                    if (element.type == "Image")
                        hud.DrawText(element.image.substr(0, static_cast<size_t>(
                                         std::max(1.0f, visibleWidth / (8.0f * ui)))),
                                     visibleX + 4.0f * ui, visibleY + 4.0f * ui,
                                     10.0f * ui, ui::text);
                    else if (!element.text.empty())
                        hud.DrawText(element.text.substr(0, static_cast<size_t>(
                                         std::max(1.0f, visibleWidth / (8.0f * ui)))),
                                     visibleX + 6.0f * ui, visibleY + 5.0f * ui,
                                     11.0f * ui, ui::text);
                }
                if (selectedGui == static_cast<int>(i))
                {
                    const float edge = std::max(1.0f, ui);
                    hud.Rect(visibleX, visibleY, visibleWidth, edge, ui::accent);
                    hud.Rect(visibleX, visibleBottom - edge,
                             visibleWidth, edge, ui::accent);
                    hud.Rect(visibleX, visibleY, edge, visibleHeight, ui::accent);
                    hud.Rect(visibleRight - edge, visibleY,
                             edge, visibleHeight, ui::accent);
                }
            }
        }

        // ---- Pop-ups (their click must not be the one that opened them) ----
        // "Loading game..." stays up briefly, then the play test starts
        if (action == Action::PlayTest) { popup = 3; loading = 1.0f; action = Action::None; }
        if (popup == 3)
        {
            const float cx = w * 0.5f;
            const float cy = h * 0.5f;
            const float cardW = std::min(520.0f * ui, w - 48.0f * ui);
            const float cardH = 190.0f * ui;
            const float cardX = cx - cardW * 0.5f;
            const float cardY = cy - cardH * 0.5f;
            hud.Rect(0, 0, w, h, ui::bg, 0.94f);
            hud.Rect(cx - 80.0f * ui, cy - 190.0f * ui, cardW + 160.0f * ui,
                     cardH + 230.0f * ui, ui::accent, 0.05f,
                     (cardW + 160.0f * ui) * 0.5f);
            ui::Card(hud, cardX, cardY, cardW, cardH, ui::surface, 18.0f * ui);
            hud.Rect(cardX + 28.0f * ui, cardY + 24.0f * ui, 34.0f * ui,
                     34.0f * ui, ui::accent, 1.0f, 10.0f * ui);
            hud.DrawTextCentered("K", cardX + 45.0f * ui, cardY + 30.0f * ui,
                                 20.0f * ui, glm::vec3(1));
            hud.DrawText("Klyro Studio", cardX + 72.0f * ui, cardY + 31.0f * ui,
                         15.0f * ui, ui::textSoft);
            ui::DrawIcon(hud, ui::Icon::Play, cardX + cardW - 44.0f * ui,
                         cardY + 41.0f * ui, 22.0f * ui, ui::accent, ui::surface);
            hud.DrawText("Loading play test", cardX + 30.0f * ui,
                         cardY + 78.0f * ui, 23.0f * ui, ui::text);
            hud.DrawText("Preparing your local world...", cardX + 30.0f * ui,
                         cardY + 112.0f * ui, 13.0f * ui, ui::muted);

            const float barW = cardW - 60.0f * ui;
            const float barX = cardX + 30.0f * ui;
            const float barY = cardY + cardH - 42.0f * ui;
            hud.Rect(barX, barY, barW, 8.0f * ui, ui::surfaceRaised,
                     1.0f, 4.0f * ui);
            hud.Rect(barX, barY, std::max(8.0f * ui, barW * (1.0f - loading)),
                     8.0f * ui, ui::accent, 1.0f, 4.0f * ui);
            loading -= std::min(dt, 0.05f);
            if (loading <= 0) { popup = 0; action = Action::PlayTest; }
        }
        else if (popup == 5 && popupShown)
        {
            const float cardW = std::min(560.0f * ui, w - 48.0f * ui);
            const float cardH = 310.0f * ui;
            const float bx = (w - cardW) * 0.5f;
            const float by = (h - cardH) * 0.5f;
            hud.Rect(0, 0, w, h, glm::vec3(0), 0.62f);
            ui::Card(hud, bx, by, cardW, cardH, ui::surface, 16.0f * ui);
            hud.DrawText("Terrain tools", bx + 24 * ui, by + 22 * ui,
                         19 * ui, ui::text);
            hud.DrawText("33 x 33 height grid, 32 x 32 paint cells, 32-unit square",
                         bx + 24 * ui, by + 52 * ui, 11 * ui, ui::muted);
            auto toolButton = [&](float x, float y, float width,
                                  const std::string& label, bool active)
            { return Button(hud, x, y, width, 34 * ui, label, active); };
            const float buttonY = by + 82 * ui;
            const float buttonW = (cardW - 64 * ui) / 3.0f;
            if (toolButton(bx + 24 * ui, buttonY, buttonW,
                           project.terrain.enabled ? "Terrain: On" : "Terrain: Off",
                           project.terrain.enabled))
            {
                history.Record(project);
                project.terrain.enabled = !project.terrain.enabled;
                terrainEditing = project.terrain.enabled;
                SetNotice(project.terrain.enabled ? "Terrain enabled" : "Terrain hidden");
            }
            if (toolButton(bx + 32 * ui + buttonW, buttonY, buttonW,
                           "Raise", terrainEditing &&
                               terrainBrush == StudioTerrainBrush::Raise))
                SelectTerrainBrush(project, StudioTerrainBrush::Raise);
            if (toolButton(bx + 40 * ui + 2 * buttonW, buttonY, buttonW,
                           "Lower", terrainEditing &&
                               terrainBrush == StudioTerrainBrush::Lower))
                SelectTerrainBrush(project, StudioTerrainBrush::Lower);
            const float secondY = buttonY + 46 * ui;
            if (toolButton(bx + 24 * ui, secondY, buttonW,
                           "Paint", terrainEditing &&
                               terrainBrush == StudioTerrainBrush::Paint))
                SelectTerrainBrush(project, StudioTerrainBrush::Paint);
            if (toolButton(bx + 32 * ui + buttonW, secondY, buttonW,
                           "Water: " + std::string(project.terrain.waterEnabled ? "On" : "Off"),
                           project.terrain.waterEnabled))
            {
                history.Record(project);
                project.terrain.enabled = true;
                project.terrain.waterEnabled = !project.terrain.waterEnabled;
                SetNotice(project.terrain.waterEnabled ? "Water enabled" : "Water disabled");
            }
            static const char* paintNames[] = {
                "Grass", "Dirt", "Sand", "Rock", "Water"};
            const std::string paintLabel =
                std::string("Paint: ") + paintNames[terrainPaint];
            if (toolButton(bx + 40 * ui + 2 * buttonW, secondY,
                           buttonW, paintLabel, false))
                terrainPaint = static_cast<std::uint8_t>((terrainPaint + 1) % 5);
            const float thirdY = secondY + 46 * ui;
            if (toolButton(bx + 24 * ui, thirdY, buttonW * 2 + 8 * ui,
                           "Export height map", false))
                ExportHeightMap(project);
            hud.DrawText("Import a PGM height map or mesh by dropping its file into Studio.",
                         bx + 24 * ui, thirdY + 48 * ui, 11 * ui, ui::muted);
            if (toolButton(bx + cardW - 144 * ui, by + cardH - 48 * ui,
                           120 * ui, "Close", false))
                popup = 0;
        }
        else if (popup == 7 && popupShown)
        {
            const float cardW = std::min(780.0f * ui, w - 48.0f * ui);
            const float cardH = 470.0f * ui;
            const float bx = (w - cardW) * 0.5f;
            const float by = (h - cardH) * 0.5f;
            hud.Rect(0, 0, w, h, glm::vec3(0), 0.66f);
            ui::Card(hud, bx, by, cardW, cardH, ui::surface, 16.0f * ui);
            hud.DrawText("Shared asset library", bx + 24.0f * ui,
                         by + 24.0f * ui, 20.0f * ui, ui::text);
            hud.DrawText("Your uploads and assets you own. New uploads enter review.",
                         bx + 24.0f * ui, by + 53.0f * ui,
                         11.0f * ui, ui::muted);
            if (libraryAssets.empty())
                hud.DrawText("No authorized assets found. Publish this project to add one.",
                             bx + 24.0f * ui, by + 102.0f * ui,
                             11.0f * ui, ui::muted);
            const int visibleAssets =
                std::min(4, static_cast<int>(libraryAssets.size()));
            for (int i = 0; i < visibleAssets; ++i)
            {
                const nlohmann::json& asset =
                    libraryAssets[static_cast<std::size_t>(i)];
                if (!asset.is_object())
                    continue;
                const long long assetId = asset.value("id", 0LL);
                const std::string name = asset.value("name", "Untitled asset");
                const std::string type = asset.value("assetType", "other");
                const std::string sourceFormat = asset.value("sourceFormat", "");
                const long long sizeBytes = asset.value("sizeBytes", 0LL);
                const std::string state = asset.value("state", "unknown");
                const float rowY = by + (92.0f + i * 76.0f) * ui;
                ui::Divider(hud, bx + 20.0f * ui, rowY - 8.0f * ui,
                            cardW - 40.0f * ui);
                std::string title = name;
                if (title.size() > 44)
                    title = title.substr(0, 41) + "...";
                hud.DrawText(title, bx + 24.0f * ui, rowY,
                             11.5f * ui, ui::text);
                std::string detail = type;
                if (!sourceFormat.empty())
                    detail += " | " + sourceFormat;
                detail += " | " + std::to_string(sizeBytes) + " bytes | " + state;
                if (detail.size() > 80)
                    detail = detail.substr(0, 77) + "...";
                hud.DrawText(detail, bx + 24.0f * ui, rowY + 20.0f * ui,
                             9.0f * ui, ui::muted);
                if (assetId > 0 && type == "studio-project" &&
                    Button(hud, bx + cardW - 190.0f * ui, rowY - 1.0f * ui,
                           78.0f * ui, 30.0f * ui, "Open", false,
                           ui::Tone::Primary))
                {
                    requestedAssetId = assetId;
                    action = Action::LoadAsset;
                    popup = 0;
                }
                else if (assetId > 0 &&
                         Button(hud, bx + cardW - 190.0f * ui, rowY - 1.0f * ui,
                                78.0f * ui, 30.0f * ui, "Copy ID"))
                {
                    window.SetClipboard(std::to_string(assetId));
                    SetNotice("Copied asset ID");
                }
            }
            const float footerY = by + cardH - 54.0f * ui;
            if (Button(hud, bx + 20.0f * ui, footerY, 170.0f * ui,
                       34.0f * ui, "Publish project", false, ui::Tone::Primary))
            {
                action = Action::PublishAsset;
                popup = 0;
            }
            if (Button(hud, bx + 204.0f * ui, footerY, 110.0f * ui,
                       34.0f * ui, "Refresh"))
                action = Action::AssetLibrary;
            if (Button(hud, bx + cardW - 120.0f * ui, footerY,
                       100.0f * ui, 34.0f * ui, "Close"))
                popup = 0;
        }
        else if (popup == 8 && popupShown)
        {
            const float cardW = std::min(760.0f * ui, w - 48.0f * ui);
            const float cardH = 470.0f * ui;
            const float bx = (w - cardW) * 0.5f;
            const float by = (h - cardH) * 0.5f;
            hud.Rect(0, 0, w, h, glm::vec3(0), 0.66f);
            ui::Card(hud, bx, by, cardW, cardH, ui::surface, 16.0f * ui);
            hud.DrawText("Studio plugins", bx + 24.0f * ui, by + 24.0f * ui,
                         20.0f * ui, ui::text);
            hud.DrawText("KlyroScript only. Each manifest change requires new approval.",
                         bx + 24.0f * ui, by + 53.0f * ui, 11.0f * ui, ui::muted);
            hud.DrawText("Manifests: Documents/KlyroStudio/Plugins/*.klyro-plugin.json",
                         bx + 24.0f * ui, by + 72.0f * ui, 10.0f * ui, ui::faint);
            if (plugins.empty())
                hud.DrawText("No valid local plugin manifests found.",
                             bx + 24.0f * ui, by + 118.0f * ui,
                             12.0f * ui, ui::muted);
            const int visiblePlugins =
                std::min(4, static_cast<int>(plugins.size()));
            for (int i = 0; i < visiblePlugins; ++i)
            {
                const StudioPluginManifest& plugin =
                    plugins[static_cast<std::size_t>(i)];
                const float rowY = by + (102.0f + i * 70.0f) * ui;
                ui::Divider(hud, bx + 20.0f * ui, rowY - 8.0f * ui,
                            cardW - 40.0f * ui);
                hud.DrawText(plugin.name + "  v" + plugin.version,
                             bx + 24.0f * ui, rowY, 12.0f * ui, ui::text);
                std::string requested = "Requests: ";
                for (std::size_t capability = 0;
                     capability < plugin.capabilities.size(); ++capability)
                {
                    if (capability != 0)
                        requested += ", ";
                    requested += plugin.capabilities[capability];
                }
                if (requested.size() > 84)
                    requested = requested.substr(0, 81) + "...";
                hud.DrawText(requested, bx + 24.0f * ui, rowY + 20.0f * ui,
                             9.5f * ui, ui::muted);
                const bool approved = StudioPluginHasGrant(pluginGrants, plugin);
                if (Button(hud, bx + cardW - 190.0f * ui, rowY - 2.0f * ui,
                           82.0f * ui, 30.0f * ui, approved ? "Run" : "Review",
                           false, approved ? ui::Tone::Primary : ui::Tone::Normal))
                {
                    if (approved)
                        RunPlugin(project, i);
                    else
                    {
                        pendingPluginIndex = i;
                        popup = 9;
                    }
                }
                if (approved &&
                    Button(hud, bx + cardW - 98.0f * ui, rowY - 2.0f * ui,
                           76.0f * ui, 30.0f * ui, "Revoke", false,
                           ui::Tone::Danger))
                {
                    const std::vector<StudioPluginGrant> previousGrants = pluginGrants;
                    RevokeStudioPlugin(pluginGrants, plugin.id);
                    std::string error;
                    if (!SaveStudioPluginGrants(pluginGrants, error))
                    {
                        pluginGrants = previousGrants;
                        SetNotice(error);
                    }
                    else
                        SetNotice("Revoked " + plugin.name);
                }
            }
            const float footerY = by + cardH - 54.0f * ui;
            if (Button(hud, bx + 20.0f * ui, footerY, 150.0f * ui,
                       34.0f * ui, "Create sample"))
            {
                std::string error;
                if (CreateStudioPluginExample(error))
                {
                    RefreshPlugins();
                    SetNotice("Created sample plugin manifest");
                }
                else
                    SetNotice(error);
            }
            if (Button(hud, bx + 182.0f * ui, footerY, 110.0f * ui,
                       34.0f * ui, "Refresh"))
                RefreshPlugins();
            if (Button(hud, bx + cardW - 120.0f * ui, footerY,
                       100.0f * ui, 34.0f * ui, "Close"))
                popup = 0;
        }
        else if (popup == 9 && popupShown)
        {
            const float cardW = std::min(620.0f * ui, w - 48.0f * ui);
            const float cardH = 300.0f * ui;
            const float bx = (w - cardW) * 0.5f;
            const float by = (h - cardH) * 0.5f;
            hud.Rect(0, 0, w, h, glm::vec3(0), 0.72f);
            ui::Card(hud, bx, by, cardW, cardH, ui::surface, 16.0f * ui);
            const bool validPending = pendingPluginIndex >= 0 &&
                pendingPluginIndex < static_cast<int>(plugins.size());
            if (validPending)
            {
                const StudioPluginManifest& plugin =
                    plugins[static_cast<std::size_t>(pendingPluginIndex)];
                hud.DrawText("Approve plugin permissions?",
                             bx + 24.0f * ui, by + 24.0f * ui,
                             19.0f * ui, ui::text);
                hud.DrawText(plugin.name + "  v" + plugin.version,
                             bx + 24.0f * ui, by + 56.0f * ui,
                             12.0f * ui, ui::accent);
                hud.DrawText(plugin.description, bx + 24.0f * ui,
                             by + 78.0f * ui, 10.5f * ui, ui::muted);
                hud.DrawText("This script runs only in the bounded KlyroScript sandbox.",
                             bx + 24.0f * ui, by + 106.0f * ui,
                             10.5f * ui, ui::muted);
                hud.DrawText("Requested capabilities:",
                             bx + 24.0f * ui, by + 132.0f * ui,
                             11.0f * ui, ui::textSoft);
                for (std::size_t i = 0; i < plugin.capabilities.size(); ++i)
                    hud.DrawText("- " + plugin.capabilities[i],
                                 bx + 38.0f * ui,
                                 by + (151.0f + i * 17.0f) * ui,
                                 10.5f * ui, ui::warning);
                if (Button(hud, bx + 24.0f * ui, by + cardH - 48.0f * ui,
                           205.0f * ui, 32.0f * ui, "Approve permissions",
                           false, ui::Tone::Primary))
                {
                    std::string error;
                    if (ApproveStudioPlugin(pluginGrants, plugin, error))
                    {
                        SetNotice("Approved " + plugin.name);
                        popup = 8;
                    }
                    else
                        SetNotice(error);
                }
                if (Button(hud, bx + 245.0f * ui, by + cardH - 48.0f * ui,
                           100.0f * ui, 32.0f * ui, "Cancel"))
                    popup = 8;
            }
            else
            {
                hud.DrawText("Plugin manifest is no longer available.",
                             bx + 24.0f * ui, by + 30.0f * ui,
                             14.0f * ui, ui::danger);
                if (Button(hud, bx + 24.0f * ui, by + cardH - 48.0f * ui,
                           100.0f * ui, 32.0f * ui, "Close"))
                    popup = 8;
            }
        }
        else if ((popup == 6 || popup == 10 || popup == 1 ||
                  popup == 2 || popup == 4) && popupShown)
        {
            if (popup == 6)
            {
                const float cardW = std::min(560.0f * ui, w - 48.0f * ui);
                const float cardH = std::min(430.0f * ui, h - 48.0f * ui);
                const float cardX = (w - cardW) * 0.5f;
                const float cardY = (h - cardH) * 0.5f;
                hud.Rect(0, 0, w, h, glm::vec3(0), 0.62f);
                ui::Card(hud, cardX, cardY, cardW, cardH, ui::surface, 16.0f * ui);
                hud.DrawText("Team Create", cardX + 24 * ui, cardY + 22 * ui,
                             19 * ui, ui::text);
                float teamY = cardY + 58 * ui;
                if (collaborationState.contains("presence") &&
                    collaborationState["presence"].is_array())
                {
                    for (const nlohmann::json& editor :
                         collaborationState["presence"])
                    {
                        if (teamY > cardY + 210 * ui)
                            break;
                        const std::string name = editor.value(
                            "displayName", editor.value("username",
                                                        std::string("Editor")));
                        const std::string selectedPart =
                            editor.value("selectedPart", std::string(""));
                        hud.DrawText(name + (selectedPart.empty()
                            ? " is in this place"
                            : " is editing " + selectedPart),
                            cardX + 24 * ui, teamY, 12 * ui, ui::textSoft);
                        teamY += 22 * ui;
                    }
                }
                hud.DrawText("Enter a username to invite", cardX + 24 * ui,
                             cardY + 238 * ui, 11 * ui, ui::muted);
                ui::Card(hud, cardX + 24 * ui, cardY + 258 * ui,
                         cardW - 48 * ui, 38 * ui, ui::surfaceRaised, 7 * ui);
                hud.DrawText(teamUsername.empty() ? "username" : teamUsername,
                             cardX + 36 * ui, cardY + 270 * ui, 13 * ui,
                             teamUsername.empty() ? ui::muted : ui::text);
                if (Button(hud, cardX + 24 * ui, cardY + 316 * ui,
                           150 * ui, 36 * ui, "Add editor", false,
                           ui::Tone::Primary) && !teamUsername.empty())
                {
                    action = Action::InviteEditor;
                    popup = 0;
                }
                if (Button(hud, cardX + 190 * ui, cardY + 316 * ui,
                           150 * ui, 36 * ui, "Add viewer") && !teamUsername.empty())
                {
                    action = Action::InviteViewer;
                    popup = 0;
                }
                if (Button(hud, cardX + cardW - 116 * ui,
                           cardY + cardH - 48 * ui, 92 * ui, 30 * ui, "Close"))
                    popup = 0;
            }
            else if (popup == 10)
            {
                const float cardW = std::min(560.0f * ui, w - 48.0f * ui);
                const float cardH = std::min(430.0f * ui, h - 48.0f * ui);
                const float cardX = (w - cardW) * 0.5f;
                const float cardY = (h - cardH) * 0.5f;
                hud.Rect(0, 0, w, h, glm::vec3(0), 0.62f);
                ui::Card(hud, cardX, cardY, cardW, cardH, ui::surface, 16.0f * ui);
                hud.DrawText("Version history", cardX + 24 * ui,
                             cardY + 22 * ui, 19 * ui, ui::text);
                const float listY = cardY + 60 * ui;
                const float rowH = 34 * ui;
                const int visibleRows = std::max(1, std::min(
                    8, static_cast<int>((cardH - 120 * ui) / rowH)));
                if (scroll != 0.0f && mouse.x >= cardX + 20 * ui &&
                    mouse.x <= cardX + cardW - 20 * ui &&
                    mouse.y >= listY && mouse.y < listY + visibleRows * rowH)
                    historyScroll += scroll > 0.0f ? -1 : 1;
                historyScroll = std::clamp(historyScroll, 0,
                    std::max(0, static_cast<int>(historyVersions.size()) - visibleRows));
                for (int row = 0; row < visibleRows; ++row)
                {
                    const int index = historyScroll + row;
                    if (index >= static_cast<int>(historyVersions.size()))
                        break;
                    const nlohmann::json& version =
                        historyVersions[static_cast<size_t>(index)];
                    const std::string label =
                        version.value("createdAt", std::string("Version")) + "  by " +
                        version.value("displayName",
                                      version.value("username", std::string("editor")));
                    if (RowButton(hud, cardX + 20 * ui, listY + row * rowH,
                                  cardW - 40 * ui, rowH - 4 * ui, label, false) &&
                        version.contains("id") &&
                        version["id"].is_number_integer())
                    {
                        selectedVersionId = version["id"].get<long long>();
                        action = Action::RestoreVersion;
                        popup = 0;
                    }
                }
                if (historyVersions.empty())
                    hud.DrawText("No saved versions yet", cardX + 24 * ui,
                                 listY + 10 * ui, 13 * ui, ui::muted);
                if (Button(hud, cardX + cardW - 116 * ui,
                           cardY + cardH - 48 * ui, 92 * ui, 30 * ui, "Close"))
                {
                    popup = 0;
                }
            }
            else
            {
            const float bx = w / 2 - 260 * ui, by = h / 2 - 70 * ui;
            hud.Rect(0, 0, w, h, glm::vec3(0), 0.62f);
            ui::Card(hud, bx, by, 520 * ui, 140 * ui, ui::surface, 16 * ui);
            hud.DrawText(popup == 1 ? "Publish this game?" :
                         popup == 4 ? "Choose a Studio template" :
                         "Save changes before leaving?",
                         bx + 24 * ui, by + 24 * ui, 19 * ui, ui::text);
            hud.DrawText(popup == 1 ? "Your project will be saved to Klyro." :
                         popup == 4 ? "Pick a starting point for your new project." :
                         "You have unsaved changes in this project.",
                         bx + 24 * ui, by + 54 * ui, 12 * ui, ui::muted);
            auto choice = [&](int i, const char* label,
                              ui::Tone tone = ui::Tone::Normal)
            { return Button(hud, bx + (20 + i * 165) * ui, by + 82 * ui, 150 * ui, 38 * ui, label, false, tone); };
            if (popup == 1)
            {
                if (choice(0, "Publish", ui::Tone::Primary)) { action = Action::Publish; popup = 0; }
                if (choice(1, "Cancel")) popup = 0;
            }
            else if (popup == 4)
            {
                if (choice(0, "Obby"))
                {
                    history.Record(project);
                    project = CreateObbyTutorialProject();
                    terrainEditing = false;
                    ClearSelection(); prefabScroll = 0; first = 0; popup = 0;
                    SetNotice("Loaded Obby template");
                }
                if (choice(1, "Racing"))
                {
                    history.Record(project);
                    project = CreateRacingTemplateProject();
                    terrainEditing = false;
                    ClearSelection(); prefabScroll = 0; first = 0; popup = 0;
                    SetNotice("Loaded Racing template");
                }
                if (choice(2, "Showcase"))
                {
                    history.Record(project);
                    project = CreateShowcaseTemplateProject();
                    terrainEditing = false;
                    ClearSelection(); prefabScroll = 0; first = 0; popup = 0;
                    SetNotice("Loaded Showcase template");
                }
            }
            else
            {
                if (choice(0, "Save changes", ui::Tone::Primary)) { action = Action::SaveAndExit; popup = 0; }
                if (choice(1, "Leave, don't save", ui::Tone::Danger))
                {
                    project = saved;
                    terrainEditing = false;
                    ClearSelection();
                    action = Action::Exit;
                    popup = 0;
                }
                if (choice(2, "Cancel")) popup = 0;
            }
            }
        }
        popupShown = popup != 0;
        hud.End();
        if (action == Action::PlayTest || action == Action::Exit) window.SetCursorCaptured(false);
        return action;
    }

private:
    struct ScriptProfileEntry
    {
        std::string scope;
        float lastMilliseconds = 0.0f;
        float totalMilliseconds = 0.0f;
        float peakMilliseconds = 0.0f;
        unsigned int runs = 0;
    };

    int mode = 1, popup = 0, drag = -1, first = 0, prefabScroll = 0;
    int workspace = 0, selectedAnimation = 0, selectedGui = -1;
    int fakePlayerCount = 0;
    bool click = false, popupShown = false, delWasDown = false, wasLooking = false;
    bool undoWasDown = false, redoWasDown = false;
    bool copyWasDown = false, pasteWasDown = false, dragHistoryRecorded = false;
    bool terrainEditing = false;
    StudioTerrainBrush terrainBrush = StudioTerrainBrush::Raise;
    std::uint8_t terrainPaint = 1;
    bool backspaceWasDown = false, previewPlaying = false;
    float snapSize = 0.5f;
    float playhead = 0.0f;
    float scriptLastMilliseconds = 0.0f;
    std::string scriptLastScope;
    unsigned int scriptRuns = 0;
    unsigned int scriptFailures = 0;
    std::vector<ScriptProfileEntry> scriptProfiles;
    StudioHistory history;
    nlohmann::json collaborationState = nlohmann::json::object();
    nlohmann::json historyVersions = nlohmann::json::array();
    int historyScroll = 0;
    bool teamBackspaceWasDown = false;
    std::vector<int> selection;
    std::vector<int> dragIndices;
    std::vector<glm::vec3> dragStartPositions;
    std::vector<glm::vec3> dragStartRotations;
    glm::vec3 dragPivot{0.0f};
    std::string notice;
    float noticeTimer = 0.0f;
    std::vector<StudioPluginManifest> plugins;
    std::vector<StudioPluginGrant> pluginGrants;
    int pendingPluginIndex = -1;
    nlohmann::json libraryAssets = nlohmann::json::array();
    long long requestedAssetId = 0;
    float loading = 0;
    float ui = 1, startValue = 0, startAngle = 0, turnSign = 1;
    glm::vec2 mouse{0}, startMouse{0}, screenAxis{0}, screen{1};
    glm::mat4 vp{1.0f};

    static int AddGuiElement(StudioProject& project, const std::string& type)
    {
        if (project.guiElements.size() >= 64)
            return -1;
        int suffix = 1;
        std::string id;
        do id = "Gui" + std::to_string(suffix++);
        while (std::any_of(project.guiElements.begin(), project.guiElements.end(),
                           [&](const StudioGuiElement& element)
                           { return element.id == id; }));
        StudioGuiElement element;
        element.id = std::move(id);
        element.type = type;
        element.text = type == "Button" ? "Button" : type == "Text" ? "Text" : "";
        if (type == "Image")
        {
            element.width = 0.2f;
            element.height = 0.2f;
        }
        project.guiElements.push_back(std::move(element));
        return static_cast<int>(project.guiElements.size()) - 1;
    }

    static const char* LayoutLabel(const std::string& layout)
    {
        if (layout == "Center")
            return "Center";
        if (layout == "StretchHorizontal")
            return "Stretch H";
        if (layout == "StretchVertical")
            return "Stretch V";
        if (layout == "Stretch")
            return "Stretch";
        return "Absolute";
    }

    bool CreateAnimationClip(StudioProject& project)
    {
        if (project.parts.empty())
        {
            SetNotice("Add a part before creating an animation");
            return false;
        }
        if (project.animations.size() >= 32)
        {
            SetNotice("The project has the maximum of 32 animation clips");
            return false;
        }
        StudioAnimation animation;
        animation.name = "Animation1";
        for (int suffix = 2; std::any_of(
                project.animations.begin(), project.animations.end(),
                [&](const StudioAnimation& item)
                { return item.name == animation.name; }); ++suffix)
            animation.name = "Animation" + std::to_string(suffix);
        const int partIndex = selected >= 0 &&
            selected < static_cast<int>(project.parts.size()) ? selected : 0;
        const StudioPart& part = project.parts[static_cast<size_t>(partIndex)];
        StudioAnimationTrack track;
        track.partName = part.name;
        track.keyframes.push_back({0.0f, part.position, part.rotation, part.size});
        track.keyframes.push_back(
            {animation.durationSeconds, part.position, part.rotation, part.size});
        animation.tracks.push_back(std::move(track));
        project.animations.push_back(std::move(animation));
        selectedAnimation = static_cast<int>(project.animations.size()) - 1;
        playhead = 0.0f;
        previewPlaying = false;
        SetNotice("Created a looping part animation");
        return true;
    }

    static void ChangeAnimationDuration(StudioAnimation& animation,
                                        float newDuration)
    {
        newDuration = std::clamp(newDuration, 0.1f, 120.0f);
        const float oldDuration = animation.durationSeconds;
        if (newDuration < oldDuration)
        {
            for (StudioAnimationTrack& track : animation.tracks)
            {
                if (track.keyframes.empty())
                    continue;
                StudioKeyframe endpoint =
                    SampleStudioAnimation(animation, track, newDuration);
                track.keyframes.erase(
                    std::remove_if(track.keyframes.begin(), track.keyframes.end(),
                        [&](const StudioKeyframe& frame)
                        { return frame.timeSeconds > newDuration; }),
                    track.keyframes.end());
                const auto existing = std::find_if(
                    track.keyframes.begin(), track.keyframes.end(),
                    [&](const StudioKeyframe& frame)
                    { return std::abs(frame.timeSeconds - newDuration) < 0.001f; });
                endpoint.timeSeconds = newDuration;
                if (existing != track.keyframes.end())
                    *existing = endpoint;
                else if (track.keyframes.size() < 128)
                {
                    track.keyframes.push_back(endpoint);
                    std::sort(track.keyframes.begin(), track.keyframes.end(),
                        [](const StudioKeyframe& a, const StudioKeyframe& b)
                        { return a.timeSeconds < b.timeSeconds; });
                }
                else
                    track.keyframes.back() = endpoint;
            }
        }
        else if (newDuration > oldDuration)
        {
            for (StudioAnimationTrack& track : animation.tracks)
            {
                if (track.keyframes.empty() ||
                    track.keyframes.back().timeSeconds >= newDuration)
                    continue;
                StudioKeyframe endpoint = track.keyframes.back();
                endpoint.timeSeconds = newDuration;
                if (track.keyframes.size() < 128)
                    track.keyframes.push_back(endpoint);
                else
                    track.keyframes.back() = endpoint;
            }
        }
        animation.durationSeconds = newDuration;
    }

    void DrawAnimationTools(Hud& hud, StudioProject& project, float top)
    {
        const float x = 12.0f * ui;
        const float y = top + 408.0f * ui;
        const float available = 146.0f * ui;
        hud.DrawText("Animation editor", x, y, 11.0f * ui, ui::muted);
        if (project.animations.empty())
        {
            hud.DrawText("Clip tracks animate named parts.", x, y + 18.0f * ui,
                         9.5f * ui, ui::faint);
            if (!popup && Button(hud, x, y + 36.0f * ui, available, 22.0f * ui,
                                 "New clip"))
                CreateAnimationClip(project);
            return;
        }

        selectedAnimation = std::clamp(
            selectedAnimation, 0, static_cast<int>(project.animations.size()) - 1);
        StudioAnimation& animation =
            project.animations[static_cast<size_t>(selectedAnimation)];
        const float half = (available - 4.0f * ui) * 0.5f;
        if (Button(hud, x, y + 18.0f * ui, half, 20.0f * ui, "< Clip"))
        {
            selectedAnimation = (selectedAnimation +
                static_cast<int>(project.animations.size()) - 1) %
                static_cast<int>(project.animations.size());
            playhead = 0.0f;
            previewPlaying = false;
        }
        hud.DrawText(animation.name.substr(0, 16), x + half + 4.0f * ui,
                     y + 21.0f * ui, 9.0f * ui, ui::text);
        if (Button(hud, x, y + 42.0f * ui, half, 20.0f * ui, "Next clip >"))
        {
            selectedAnimation = (selectedAnimation + 1) %
                static_cast<int>(project.animations.size());
            playhead = 0.0f;
            previewPlaying = false;
        }
        if (Button(hud, x + half + 4.0f * ui, y + 42.0f * ui,
                   half, 20.0f * ui, previewPlaying ? "Pause" : "Preview"))
            previewPlaying = !previewPlaying;
        if (Button(hud, x, y + 66.0f * ui, half, 20.0f * ui,
                   animation.loop ? "Loop: On" : "Loop: Off", animation.loop))
            animation.loop = !animation.loop;
        char durationText[16];
        std::snprintf(durationText, sizeof(durationText), "%.1fs",
                      animation.durationSeconds);
        if (Button(hud, x + half + 4.0f * ui, y + 66.0f * ui,
                   18.0f * ui, 20.0f * ui, "-"))
        {
            ChangeAnimationDuration(animation, animation.durationSeconds - 0.5f);
            playhead = std::min(playhead, animation.durationSeconds);
        }
        hud.DrawText(durationText, x + half + 24.0f * ui,
                     y + 70.0f * ui, 8.0f * ui, ui::textSoft);
        if (Button(hud, x + available - 18.0f * ui, y + 66.0f * ui,
                   18.0f * ui, 20.0f * ui, "+"))
        {
            ChangeAnimationDuration(animation, animation.durationSeconds + 0.5f);
            playhead = std::min(playhead, animation.durationSeconds);
        }

        const float timelineY = y + 96.0f * ui;
        hud.Rect(x, timelineY + 5.0f * ui, available, 2.0f * ui, ui::borderSoft);
        const float timelineWidth = std::clamp(
            playhead / animation.durationSeconds, 0.0f, 1.0f) * available;
        hud.Rect(x, timelineY + 4.0f * ui, timelineWidth, 4.0f * ui, ui::accent);
        if (click && mouse.x >= x && mouse.x <= x + available &&
            mouse.y >= timelineY && mouse.y <= timelineY + 14.0f * ui)
        {
            playhead = animation.durationSeconds *
                std::clamp((mouse.x - x) / available, 0.0f, 1.0f);
            previewPlaying = false;
        }
        char timeText[48];
        std::snprintf(timeText, sizeof(timeText), "%.2f / %.2f sec  (%zu keys)",
                      playhead, animation.durationSeconds,
                      animation.tracks.empty() ? size_t{0} :
                          animation.tracks.front().keyframes.size());
        hud.DrawText(timeText, x, timelineY + 12.0f * ui, 8.5f * ui, ui::faint);

        if (Button(hud, x, y + 122.0f * ui, available, 20.0f * ui,
                   "Keyframe selected part"))
        {
            if (selected < 0 || selected >= static_cast<int>(project.parts.size()))
                SetNotice("Select a part to keyframe");
            else
            {
                StudioPart& part = project.parts[static_cast<size_t>(selected)];
                auto found = std::find_if(animation.tracks.begin(), animation.tracks.end(),
                    [&](const StudioAnimationTrack& track)
                    { return track.partName == part.name; });
                if (found == animation.tracks.end())
                {
                    animation.tracks.push_back({part.name, {}});
                    found = animation.tracks.end() - 1;
                }
                auto key = std::find_if(found->keyframes.begin(), found->keyframes.end(),
                    [&](const StudioKeyframe& frame)
                    { return std::abs(frame.timeSeconds - playhead) < 0.025f; });
                const StudioKeyframe value{
                    playhead, part.position, part.rotation, part.size};
                if (key != found->keyframes.end())
                    *key = value;
                else if (found->keyframes.size() < 128)
                    found->keyframes.push_back(value);
                else
                {
                    SetNotice("This track already has 128 keyframes");
                    return;
                }
                std::sort(found->keyframes.begin(), found->keyframes.end(),
                    [](const StudioKeyframe& a, const StudioKeyframe& b)
                    { return a.timeSeconds < b.timeSeconds; });
                SetNotice("Saved keyframe for " + part.name);
            }
        }
        if (Button(hud, x, y + 146.0f * ui, available, 20.0f * ui,
                   "Remove nearest keyframe"))
        {
            if (selected >= 0 && selected < static_cast<int>(project.parts.size()))
            {
                const std::string& partName =
                    project.parts[static_cast<size_t>(selected)].name;
                const auto track = std::find_if(animation.tracks.begin(),
                    animation.tracks.end(), [&](const StudioAnimationTrack& item)
                    { return item.partName == partName; });
                if (track != animation.tracks.end() && track->keyframes.size() > 1)
                {
                    auto nearest = std::min_element(track->keyframes.begin(),
                        track->keyframes.end(), [&](const StudioKeyframe& a,
                                                    const StudioKeyframe& b)
                        {
                            return std::abs(a.timeSeconds - playhead) <
                                   std::abs(b.timeSeconds - playhead);
                        });
                    track->keyframes.erase(nearest);
                    SetNotice("Removed keyframe");
                }
            }
        }
        if (Button(hud, x, y + 170.0f * ui, available, 20.0f * ui,
                   "New animation clip"))
            CreateAnimationClip(project);
        if (Button(hud, x, y + 194.0f * ui, available, 20.0f * ui,
                   "Delete current clip", false, ui::Tone::Danger))
        {
            project.animations.erase(
                project.animations.begin() + selectedAnimation);
            selectedAnimation = project.animations.empty() ? 0 :
                std::min(selectedAnimation,
                         static_cast<int>(project.animations.size()) - 1);
            playhead = 0.0f;
            previewPlaying = false;
            SetNotice("Deleted animation clip");
            if (project.animations.empty())
                return;
        }
    }

    void DrawGuiTools(Window& window, Hud& hud, StudioProject& project,
                      float top, float h, float left)
    {
        const float x = 12.0f * ui;
        const float y = top + 408.0f * ui;
        const float available = 146.0f * ui;
        const float half = (available - 4.0f * ui) * 0.5f;
        hud.DrawText("Screen GUI editor", x, y, 11.0f * ui, ui::muted);
        const char* types[4] = {"Frame", "Text", "Button", "Image"};
        for (int i = 0; i < 4; ++i)
        {
            const float bx = x + (i % 2) * (half + 4.0f * ui);
            const float by = y + 18.0f * ui + (i / 2) * 22.0f * ui;
            if (Button(hud, bx, by, half, 19.0f * ui,
                       std::string("+ ") + types[i]))
            {
                selectedGui = AddGuiElement(project, types[i]);
                if (selectedGui < 0)
                    SetNotice("Project has the maximum of 64 GUI elements");
            }
        }
        for (size_t i = 0; i < project.guiElements.size(); ++i)
        {
            const float rowY = y + 66.0f * ui + static_cast<float>(i) * 17.0f * ui;
            if (rowY + 16.0f * ui > h - 156.0f * ui)
                break;
            if (RowButton(hud, x, rowY, available, 15.0f * ui,
                          project.guiElements[i].id + "  " +
                              project.guiElements[i].type,
                          selectedGui == static_cast<int>(i)) && !popup)
                selectedGui = static_cast<int>(i);
        }
        if (selectedGui < 0 ||
            selectedGui >= static_cast<int>(project.guiElements.size()))
        {
            hud.DrawText("Select an element to edit.", x, h - 112.0f * ui,
                         9.0f * ui, ui::faint);
            return;
        }
        StudioGuiElement& element =
            project.guiElements[static_cast<size_t>(selectedGui)];
        if (workspace == 2 && !popup)
        {
            std::string typed = window.ConsumeTypedText();
            if (!typed.empty() && element.text.size() + typed.size() <= 256)
                element.text += typed;
            const bool backspace = window.IsKeyDown(GLFW_KEY_BACKSPACE);
            if (backspace && !backspaceWasDown && !element.text.empty())
            {
                size_t last = element.text.size() - 1;
                while (last > 0 &&
                       (static_cast<unsigned char>(element.text[last]) & 0xC0) == 0x80)
                    --last;
                element.text.erase(last);
            }
            backspaceWasDown = backspace;
        }
        const float propertyY = h - 140.0f * ui;
        hud.Rect(8.0f * ui, propertyY - 5.0f * ui, left - 16.0f * ui,
                 103.0f * ui, ui::sidebar, 0.97f, 7.0f * ui);
        hud.DrawText(element.id + "  " + element.type, x, propertyY, 9.0f * ui,
                     ui::accent);
        hud.DrawText("Text: " + element.text.substr(0, 18), x,
                     propertyY + 14.0f * ui, 8.5f * ui, ui::textSoft);
        hud.DrawText("Type to edit; Backspace deletes.", x,
                     propertyY + 27.0f * ui, 7.5f * ui, ui::faint);
        char dimensions[64];
        std::snprintf(dimensions, sizeof(dimensions), "x %.2f y %.2f",
                      element.x, element.y);
        hud.DrawText(dimensions, x, propertyY + 39.0f * ui, 8.0f * ui, ui::textSoft);
        if (Button(hud, x + 84.0f * ui, propertyY + 36.0f * ui,
                   28.0f * ui, 16.0f * ui, "X-"))
            element.x = std::clamp(element.x - 0.02f, 0.0f, 1.0f);
        if (Button(hud, x + 114.0f * ui, propertyY + 36.0f * ui,
                   28.0f * ui, 16.0f * ui, "X+"))
            element.x = std::clamp(element.x + 0.02f, 0.0f, 1.0f);
        if (Button(hud, x + 84.0f * ui, propertyY + 55.0f * ui,
                   28.0f * ui, 16.0f * ui, "Y-"))
            element.y = std::clamp(element.y - 0.02f, 0.0f, 1.0f);
        if (Button(hud, x + 114.0f * ui, propertyY + 55.0f * ui,
                   28.0f * ui, 16.0f * ui, "Y+"))
            element.y = std::clamp(element.y + 0.02f, 0.0f, 1.0f);
        if (Button(hud, x + 84.0f * ui, propertyY + 74.0f * ui,
                   28.0f * ui, 16.0f * ui, "W-"))
            element.width = std::clamp(element.width - 0.02f, 0.02f, 1.0f);
        if (Button(hud, x + 114.0f * ui, propertyY + 74.0f * ui,
                   28.0f * ui, 16.0f * ui, "W+"))
            element.width = std::clamp(element.width + 0.02f, 0.02f, 1.0f);
        if (Button(hud, x + 84.0f * ui, propertyY + 93.0f * ui,
                   28.0f * ui, 16.0f * ui, "H-"))
            element.height = std::clamp(element.height - 0.02f, 0.02f, 1.0f);
        if (Button(hud, x + 114.0f * ui, propertyY + 93.0f * ui,
                   28.0f * ui, 16.0f * ui, "H+"))
            element.height = std::clamp(element.height + 0.02f, 0.02f, 1.0f);
        if (Button(hud, x, propertyY + 58.0f * ui, 72.0f * ui,
                   18.0f * ui, LayoutLabel(element.layout)))
        {
            static const char* layouts[] = {
                "Absolute", "Center", "StretchHorizontal",
                "StretchVertical", "Stretch"};
            const auto found = std::find_if(std::begin(layouts), std::end(layouts),
                [&](const char* value) { return element.layout == value; });
            const size_t index = found == std::end(layouts) ? 0 :
                (static_cast<size_t>(found - std::begin(layouts)) + 1) % 5;
            element.layout = layouts[index];
        }
        if (element.type == "Button")
        {
            const std::vector<std::string> functions =
                StudioScriptFunctions(project.script);
            if (Button(hud, x + 76.0f * ui, propertyY + 77.0f * ui,
                       70.0f * ui, 16.0f * ui,
                       element.scriptFunction.empty() ? "Set callback" :
                           element.scriptFunction.substr(0, 12)))
            {
                if (functions.empty())
                    SetNotice("Add function(\"name\") to the project script first");
                else
                {
                    auto found = std::find(functions.begin(), functions.end(),
                                           element.scriptFunction);
                    const size_t index = found == functions.end() ? 0 :
                        (static_cast<size_t>(found - functions.begin()) + 1) %
                            functions.size();
                    element.scriptFunction = functions[index];
                    SetNotice("Button calls " + element.scriptFunction);
                }
            }
        }
        else if (element.type == "Image" &&
                 Button(hud, x + 76.0f * ui, propertyY + 77.0f * ui,
                        70.0f * ui, 16.0f * ui, element.image))
        {
            static const char* images[] = {"Checker", "Stripes", "Bricks", "Tiles", "Wood"};
            const auto found = std::find_if(std::begin(images), std::end(images),
                [&](const char* value) { return element.image == value; });
            const size_t index = found == std::end(images) ? 0 :
                (static_cast<size_t>(found - std::begin(images)) + 1) % 5;
            element.image = images[index];
        }
        if (Button(hud, x, propertyY + 77.0f * ui, 72.0f * ui,
                   16.0f * ui, "Delete element", false, ui::Tone::Danger))
        {
            project.guiElements.erase(
                project.guiElements.begin() + selectedGui);
            selectedGui = -1;
            SetNotice("Deleted GUI element");
        }
    }

    void DrawPerformanceTools(Hud& hud, const StudioProject& project,
                              float top, float h, float left)
    {
        const float x = 12.0f * ui;
        const float y = top + 408.0f * ui;
        const float available = 146.0f * ui;
        hud.DrawText("Scene performance", x, y, 11.0f * ui, ui::muted);
        const size_t triangles = project.parts.size() * 12 + 2;
        const size_t drawCalls = project.parts.size() + 1;
        hud.DrawText("Parts: " + std::to_string(project.parts.size()),
                     x, y + 20.0f * ui, 10.0f * ui, ui::text);
        hud.DrawText("Triangles: " + std::to_string(triangles),
                     x, y + 39.0f * ui, 10.0f * ui, ui::text);
        hud.DrawText("Scene draw calls: " + std::to_string(drawCalls),
                     x, y + 58.0f * ui, 10.0f * ui, ui::text);
        hud.DrawText("Texture memory: 0 B (procedural)",
                     x, y + 77.0f * ui, 8.5f * ui, ui::textSoft);
        if (project.geometryExtensions.contains("meshes"))
            hud.DrawText("Imported mesh totals not included",
                         x, y + 91.0f * ui, 7.5f * ui, ui::faint);
        else
            hud.DrawText("Built-in patterns allocate no textures",
                         x, y + 91.0f * ui, 7.5f * ui, ui::faint);
        char profile[80];
        const auto currentProfile = std::find_if(
            scriptProfiles.begin(), scriptProfiles.end(),
            [&](const ScriptProfileEntry& entry)
            { return entry.scope == scriptLastScope; });
        const unsigned int scopeRuns = currentProfile == scriptProfiles.end()
            ? 0 : currentProfile->runs;
        const float average = scopeRuns == 0 ? 0.0f :
            currentProfile->totalMilliseconds / static_cast<float>(scopeRuns);
        const float peak = currentProfile == scriptProfiles.end()
            ? 0.0f : currentProfile->peakMilliseconds;
        const std::string latestScope = scriptLastScope.substr(0, 12) + " ";
        std::snprintf(profile, sizeof(profile), "%s%.3fms last (%u/%u runs)",
                      latestScope.c_str(), scriptLastMilliseconds, scopeRuns,
                      scriptRuns);
        hud.DrawText(profile, x, y + 111.0f * ui, 8.5f * ui, ui::text);
        std::snprintf(profile, sizeof(profile), "Avg %.3f / peak %.3f ms; %u errors",
                      average, peak, scriptFailures);
        hud.DrawText(profile, x, y + 125.0f * ui, 7.5f * ui, ui::textSoft);

        const float controlsY = h - 122.0f * ui;
        hud.Rect(8.0f * ui, controlsY - 5.0f * ui, left - 16.0f * ui,
                 38.0f * ui, ui::sidebar, 0.97f, 7.0f * ui);
        hud.DrawText("Play-test fake players", x, controlsY, 8.5f * ui, ui::muted);
        if (Button(hud, x + 104.0f * ui, controlsY - 2.0f * ui,
                   18.0f * ui, 16.0f * ui, "-"))
            fakePlayerCount = std::max(0, fakePlayerCount - 1);
        hud.DrawText(std::to_string(fakePlayerCount), x + 126.0f * ui,
                     controlsY, 10.0f * ui, ui::text);
        if (Button(hud, x + 138.0f * ui, controlsY - 2.0f * ui,
                   18.0f * ui, 16.0f * ui, "+"))
            fakePlayerCount = std::min(4, fakePlayerCount + 1);
    }

    void SetNotice(const std::string& text)
    {
        notice = text;
        noticeTimer = 3.0f;
    }

    void SelectTerrainBrush(StudioProject& project, StudioTerrainBrush brush)
    {
        if (!project.terrain.enabled)
        {
            history.Record(project);
            project.terrain.enabled = true;
        }
        terrainEditing = true;
        terrainBrush = brush;
        popup = 0;
        SetNotice(brush == StudioTerrainBrush::Paint
            ? "Terrain paint brush selected" : "Terrain sculpt brush selected");
    }

    void ExportHeightMap(const StudioProject& project)
    {
        const char* home = std::getenv(
#ifdef _WIN32
            "USERPROFILE"
#else
            "HOME"
#endif
        );
        if (!home || *home == '\0')
        {
            SetNotice("Could not locate the user home directory");
            return;
        }
        const std::filesystem::path path =
            std::filesystem::path(home) / "Documents" / "KlyroStudio" /
            "terrain-heightmap.pgm";
        std::string error;
        if (!ExportStudioHeightMap(path, project.terrain, error))
        {
            SetNotice(error);
            return;
        }
        SetNotice("Height map exported to Documents/KlyroStudio");
    }

    void RefreshPlugins()
    {
        std::string error;
        if (!LoadStudioPluginManifests(plugins, error) ||
            !LoadStudioPluginGrants(pluginGrants, error))
        {
            SetNotice(error);
            return;
        }
        SetNotice("Plugin list refreshed");
    }

    void ImportDroppedFiles(Window& window, StudioProject& project)
    {
        for (const std::string& dropped : window.ConsumeDroppedFiles())
        {
            const std::filesystem::path path(dropped);
            std::string extension = path.extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::string error;
            if (extension == ".pgm")
            {
                StudioTerrain imported = project.terrain;
                if (!ImportStudioHeightMap(path, imported, error))
                {
                    SetNotice(error);
                    continue;
                }
                history.Record(project);
                project.terrain = std::move(imported);
                SetNotice("Height map imported");
                continue;
            }
            if (extension != ".gltf" && extension != ".glb" &&
                extension != ".fbx")
            {
                SetNotice("Drop a PGM height map or glTF/GLB/ASCII FBX mesh");
                continue;
            }
            if (project.parts.size() >= 256 || project.meshes.size() >= 64)
            {
                SetNotice("The project has reached its part or mesh asset limit");
                continue;
            }
            std::string baseName = path.stem().string();
            baseName.erase(std::remove_if(baseName.begin(), baseName.end(),
                [](unsigned char c)
                {
                    return !((c >= 'a' && c <= 'z') ||
                             (c >= 'A' && c <= 'Z') ||
                             (c >= '0' && c <= '9') ||
                             c == ' ' || c == '_' || c == '-');
                }), baseName.end());
            if (baseName.empty())
                baseName = "Mesh";
            if (baseName.size() > 40)
                baseName.resize(40);
            const std::string name = UniqueMeshName(project, baseName);
            StudioMeshAsset asset;
            StudioPart part;
            if (!ImportStudioMeshFile(path, name, asset, part, error))
            {
                SetNotice(error);
                continue;
            }
            const auto reused = std::find_if(project.meshes.begin(), project.meshes.end(),
                [&](const StudioMeshAsset& existing)
                { return existing.assetId == asset.assetId; });
            const bool addAsset = reused == project.meshes.end();
            if (!addAsset)
                part.meshName = reused->name;
            part.name = UniquePartName(project, part.name);
            history.Record(project);
            if (addAsset)
                project.meshes.push_back(std::move(asset));
            project.parts.push_back(std::move(part));
            selected = static_cast<int>(project.parts.size()) - 1;
            selection = {selected};
            terrainEditing = false;
            SetNotice(addAsset ? "Mesh imported and compressed" :
                                 "Existing mesh asset inserted");
        }
    }

    static std::string UniqueMeshName(const StudioProject& project,
                                      const std::string& base)
    {
        const std::string root = base.substr(0, 40);
        auto inUse = [&](const std::string& name)
        {
            return std::any_of(project.meshes.begin(), project.meshes.end(),
                       [&](const StudioMeshAsset& asset) { return asset.name == name; }) ||
                   std::any_of(project.parts.begin(), project.parts.end(),
                       [&](const StudioPart& part) { return part.name == name; });
        };
        if (!inUse(root))
            return root;
        for (int suffix = 2; suffix < 100000; ++suffix)
        {
            const std::string ending = "_" + std::to_string(suffix);
            const std::string candidate =
                root.substr(0, 48 - ending.size()) + ending;
            if (!inUse(candidate))
                return candidate;
        }
        return "Mesh";
    }

    void ApplySolidOperation(StudioProject& project, StudioSolidOperation operation)
    {
        const std::vector<int> indices = SelectedSorted(project);
        if (indices.size() != 2)
        {
            SetNotice("Select exactly two unrotated box parts");
            return;
        }
        const std::string base = operation == StudioSolidOperation::Union ? "Union" :
            operation == StudioSolidOperation::Subtract ? "Subtract" : "Intersect";
        const std::string name = UniqueMeshName(project, base);
        StudioMeshAsset asset;
        StudioPart result;
        std::string error;
        if (!CreateStudioSolidResult(operation,
                project.parts[static_cast<std::size_t>(indices[0])],
                project.parts[static_cast<std::size_t>(indices[1])],
                name, asset, result, error))
        {
            SetNotice(error);
            return;
        }
        const auto reused = std::find_if(project.meshes.begin(), project.meshes.end(),
            [&](const StudioMeshAsset& existing)
            { return existing.assetId == asset.assetId; });
        const bool addAsset = reused == project.meshes.end();
        if (addAsset && project.meshes.size() >= 64)
        {
            SetNotice("The project has the maximum of 64 mesh assets");
            return;
        }
        if (!addAsset)
            result.meshName = reused->name;
        history.Record(project);
        for (auto index = indices.rbegin(); index != indices.rend(); ++index)
            project.parts.erase(project.parts.begin() + *index);
        result.name = UniquePartName(project, result.name);
        if (addAsset)
            project.meshes.push_back(std::move(asset));
        project.parts.push_back(std::move(result));
        selected = static_cast<int>(project.parts.size()) - 1;
        selection = {selected};
        drag = -1;
        SetNotice(base + " created");
    }

    void RunPlugin(StudioProject& project, int index)
    {
        if (index < 0 || index >= static_cast<int>(plugins.size()))
            return;
        const StudioPluginManifest& plugin =
            plugins[static_cast<std::size_t>(index)];
        StudioProject candidate = project;
        std::string output;
        std::string error;
        if (!RunStudioPlugin(candidate, plugin, pluginGrants, output, error))
        {
            SetNotice(error);
            return;
        }
        const bool canEdit = std::find(plugin.capabilities.begin(),
                                       plugin.capabilities.end(), "scene.edit") !=
                             plugin.capabilities.end();
        if (canEdit)
        {
            history.Record(project);
            project = std::move(candidate);
        }
        SetNotice(output.empty() ? "Ran plugin " + plugin.name : output);
    }

    float Snap(float value) const
    {
        return snapSize > 0.0f ? std::round(value / snapSize) * snapSize : value;
    }

    void CycleSnap()
    {
        static const float sizes[] = {0.0f, 0.5f, 1.0f, 2.0f};
        int current = 0;
        for (int i = 0; i < 4; ++i)
            if (sizes[i] == snapSize)
                current = i;
        snapSize = sizes[(current + 1) % 4];
        if (snapSize <= 0.0f)
            SetNotice("Grid snap off");
        else
        {
            char text[32];
            std::snprintf(text, sizeof(text), "Grid snap %.1f", snapSize);
            SetNotice(text);
        }
    }

    bool IsSelected(int index) const
    {
        return std::find(selection.begin(), selection.end(), index) != selection.end();
    }

    std::vector<int> SelectedSorted(const StudioProject& project) const
    {
        std::vector<int> result;
        const int total = static_cast<int>(project.parts.size());
        for (int index : selection)
        {
            if (index >= 0 && index < total &&
                std::find(result.begin(), result.end(), index) == result.end())
                result.push_back(index);
        }
        if (result.empty() && selected >= 0 && selected < total)
            result.push_back(selected);
        std::sort(result.begin(), result.end());
        return result;
    }

    void NormalizeSelection(const StudioProject& project)
    {
        const int total = static_cast<int>(project.parts.size());
        std::vector<int> valid;
        for (int index : selection)
        {
            if (index >= 0 && index < total &&
                std::find(valid.begin(), valid.end(), index) == valid.end())
                valid.push_back(index);
        }
        std::sort(valid.begin(), valid.end());
        selection = std::move(valid);
        if (selected < 0 || selected >= total)
            selected = selection.empty() ? -1 : selection.back();
        else if (selection.empty())
            selection.push_back(selected);
        else if (!IsSelected(selected))
        {
            selection.push_back(selected);
            std::sort(selection.begin(), selection.end());
        }
    }

    void ToggleSelect(int index)
    {
        auto found = std::find(selection.begin(), selection.end(), index);
        if (found != selection.end())
        {
            selection.erase(found);
            if (selected == index)
                selected = selection.empty() ? -1 : selection.back();
        }
        else
        {
            selection.push_back(index);
            std::sort(selection.begin(), selection.end());
            selected = index;
        }
        drag = -1;
    }

    void SelectPart(int index, bool additive, const StudioProject& project)
    {
        if (index < 0 || index >= static_cast<int>(project.parts.size()))
        {
            if (!additive)
                ClearSelection();
            else
                selected = selection.empty() ? -1 : selection.back();
            return;
        }
        if (additive)
        {
            ToggleSelect(index);
            return;
        }
        const StudioPart& part = project.parts[static_cast<size_t>(index)];
        std::vector<int> target;
        if (!part.group.empty())
        {
            for (int i = 0; i < static_cast<int>(project.parts.size()); ++i)
                if (project.parts[static_cast<size_t>(i)].group == part.group)
                    target.push_back(i);
        }
        if (target.empty())
            target.push_back(index);
        selection = std::move(target);
        selected = index;
        drag = -1;
    }

    bool CopySelection(const StudioProject& project)
    {
        std::vector<int> indices = SelectedSorted(project);
        return !indices.empty() && history.Copy(project, indices);
    }

    void SnapHorizontal(glm::vec3& position) const
    {
        position.x = Snap(position.x);
        position.z = Snap(position.z);
    }

    void PasteClipboard(StudioProject& project)
    {
        if (!history.CanPaste(project))
        {
            SetNotice("There is no room for more parts");
            return;
        }
        history.Record(project);
        std::vector<int> pasted = history.Paste(project);
        for (int index : pasted)
        {
            if (index < 0 || index >= static_cast<int>(project.parts.size()))
                continue;
            SnapHorizontal(project.parts[static_cast<size_t>(index)].position);
        }
        selection = pasted;
        selected = pasted.empty() ? -1 : pasted.back();
        drag = -1;
        if (!pasted.empty())
            SetNotice("Pasted " + std::to_string(pasted.size()) + " parts");
    }

    void DuplicateSelection(StudioProject& project)
    {
        if (SelectedSorted(project).empty())
            return;
        if (!CopySelection(project))
            return;
        PasteClipboard(project);
    }

    void DeleteSelection(StudioProject& project)
    {
        std::vector<int> indices = SelectedSorted(project);
        if (indices.empty())
            return;
        std::vector<std::string> removedNames;
        for (int index : indices)
            removedNames.push_back(project.parts[static_cast<size_t>(index)].name);
        history.Record(project);
        for (auto it = indices.rbegin(); it != indices.rend(); ++it)
        {
            if (*it >= 0 && *it < static_cast<int>(project.parts.size()))
                project.parts.erase(project.parts.begin() + *it);
        }
        for (StudioAnimation& animation : project.animations)
        {
            animation.tracks.erase(
                std::remove_if(animation.tracks.begin(), animation.tracks.end(),
                    [&](const StudioAnimationTrack& track)
                    {
                        return std::find(removedNames.begin(), removedNames.end(),
                                         track.partName) != removedNames.end();
                    }),
                animation.tracks.end());
        }
        project.animations.erase(
            std::remove_if(project.animations.begin(), project.animations.end(),
                [](const StudioAnimation& animation)
                { return animation.tracks.empty(); }),
            project.animations.end());
        if (project.animations.empty())
            selectedAnimation = 0;
        else
            selectedAnimation = std::clamp(
                selectedAnimation, 0,
                static_cast<int>(project.animations.size()) - 1);
        previewPlaying = false;
        ClearSelection();
        SetNotice("Deleted selection");
    }

    static std::string UniqueGroupName(const StudioProject& project, const std::string& base,
                                       bool allowExact = false)
    {
        auto inUse = [&](const std::string& name)
        {
            return std::any_of(project.parts.begin(), project.parts.end(),
                               [&](const StudioPart& part) { return part.group == name; });
        };
        const std::string root = base.empty() ? "Group" : base;
        const std::string trimmed = root.substr(0, 48);
        if (allowExact && !trimmed.empty() && !inUse(trimmed))
            return trimmed;
        const int start = allowExact && !trimmed.empty() ? 2 : 1;
        for (int number = start; number < 100000; ++number)
        {
            const std::string suffix = std::to_string(number);
            const std::string candidate = root.substr(
                0, suffix.size() < 48 ? 48 - suffix.size() : 40) + suffix;
            if (!inUse(candidate))
                return candidate;
        }
        return "Group";
    }

    static std::string PrefabUniqueName(const StudioProject& project,
                                        const std::string& base, bool numbered)
    {
        auto inUse = [&](const std::string& name)
        {
            return std::any_of(project.prefabs.begin(), project.prefabs.end(),
                               [&](const StudioPrefab& prefab) { return prefab.name == name; });
        };
        const std::string trimmed = base.substr(0, 48);
        if (!numbered && !trimmed.empty() && !inUse(trimmed))
            return trimmed;
        const std::string root = base.empty() ? "Prefab" : base;
        for (int number = 1; number < 100000; ++number)
        {
            const std::string suffix = std::to_string(number);
            const std::string candidate = root.substr(
                0, suffix.size() < 48 ? 48 - suffix.size() : 40) + suffix;
            if (!inUse(candidate))
                return candidate;
        }
        return "Prefab";
    }

    void GroupSelection(StudioProject& project, bool group)
    {
        std::vector<int> indices = SelectedSorted(project);
        if (indices.empty())
        {
            SetNotice("Select parts first");
            return;
        }
        if (group && indices.size() < 2)
        {
            SetNotice("Select at least two parts to group");
            return;
        }
        if (!group)
        {
            const bool anyGrouped = std::any_of(indices.begin(), indices.end(),
                [&](int index) { return !project.parts[static_cast<size_t>(index)].group.empty(); });
            if (!anyGrouped)
            {
                SetNotice("Selection is not grouped");
                return;
            }
            history.Record(project);
            for (int index : indices)
                project.parts[static_cast<size_t>(index)].group.clear();
            SetNotice("Ungrouped selection");
            return;
        }
        const std::string name = UniqueGroupName(project, "Group");
        history.Record(project);
        for (int index : indices)
            project.parts[static_cast<size_t>(index)].group = name;
        SetNotice("Grouped as " + name);
    }

    void SavePrefab(StudioProject& project)
    {
        std::vector<int> indices = SelectedSorted(project);
        if (indices.empty())
        {
            SetNotice("Select parts to save as a prefab");
            return;
        }
        if (indices.size() > 64)
        {
            SetNotice("A prefab can hold at most 64 parts");
            return;
        }
        if (project.prefabs.size() >= 24)
        {
            SetNotice("The project has the maximum of 24 prefabs");
            return;
        }
        std::string commonGroup = project.parts[static_cast<size_t>(indices[0])].group;
        if (!commonGroup.empty())
        {
            for (int index : indices)
                if (project.parts[static_cast<size_t>(index)].group != commonGroup)
                {
                    commonGroup.clear();
                    break;
                }
        }
        const std::string baseName = commonGroup.empty() ? "Prefab" : commonGroup;
        const std::string name = PrefabUniqueName(project, baseName, commonGroup.empty());
        StudioPrefab prefab;
        prefab.name = name;
        const glm::vec3 anchor = project.parts[static_cast<size_t>(indices[0])].position;
        for (int index : indices)
        {
            StudioPart part = project.parts[static_cast<size_t>(index)];
            part.position -= anchor;
            prefab.parts.push_back(std::move(part));
        }
        history.Record(project);
        project.prefabs.push_back(std::move(prefab));
        SetNotice("Saved prefab " + name);
    }

    static std::string UniquePartName(const StudioProject& project, std::string base)
    {
        if (base.empty())
            base = "Part";
        base = base.substr(0, 40);
        auto inUse = [&](const std::string& name)
        {
            return std::any_of(project.parts.begin(), project.parts.end(),
                               [&](const StudioPart& part) { return part.name == name; });
        };
        if (base.size() <= 48 && !inUse(base))
            return base;
        for (int number = 2; number < 100000; ++number)
        {
            const std::string suffix = "_" + std::to_string(number);
            const std::string candidate = base.substr(
                0, suffix.size() < 48 ? 48 - suffix.size() : 40) + suffix;
            if (!inUse(candidate))
                return candidate;
        }
        return base;
    }

    void InsertPrefab(StudioProject& project, int prefabIndex)
    {
        if (prefabIndex < 0 || prefabIndex >= static_cast<int>(project.prefabs.size()))
            return;
        const StudioPrefab prefab = project.prefabs[static_cast<size_t>(prefabIndex)];
        if (prefab.parts.empty())
            return;
        if (project.parts.size() + prefab.parts.size() > 256)
        {
            SetNotice("There is no room for this prefab (256-part limit)");
            return;
        }
        history.Record(project);
        glm::vec3 target = camera.position + camera.Forward() * 10.0f;
        SnapHorizontal(target);
        target.y = std::max(0.5f, target.y);
        const std::string groupName = UniqueGroupName(project, prefab.name, true);
        std::vector<int> inserted;
        for (const StudioPart& source : prefab.parts)
        {
            StudioPart part = source;
            part.name = UniquePartName(project, source.name);
            part.position += target;
            part.position.x = std::clamp(part.position.x, -10000.0f, 10000.0f);
            part.position.y = std::clamp(part.position.y, -10000.0f, 10000.0f);
            part.position.z = std::clamp(part.position.z, -10000.0f, 10000.0f);
            part.group = groupName;
            project.parts.push_back(std::move(part));
            inserted.push_back(static_cast<int>(project.parts.size()) - 1);
        }
        selection = inserted;
        selected = inserted.empty() ? -1 : inserted.back();
        drag = -1;
        SetNotice("Inserted prefab " + prefab.name);
    }

    static const std::vector<std::string>& Materials()
    {
        static const std::vector<std::string> materials = {
            "Plastic", "Metal", "Neon", "Rubber", "Wood", "Stone"};
        return materials;
    }

    static const std::vector<std::string>& Textures()
    {
        static const std::vector<std::string> textures = {
            "None", "Checker", "Stripes", "Bricks", "Tiles", "Wood"};
        return textures;
    }

    void CycleMaterial(StudioProject& project, int direction)
    {
        std::vector<int> indices = SelectedSorted(project);
        if (indices.empty())
            return;
        const int primaryIndex = selected >= 0 && selected < static_cast<int>(project.parts.size())
            ? selected : indices.back();
        const StudioPart& primary = project.parts[static_cast<size_t>(primaryIndex)];
        const std::vector<std::string>& values = Materials();
        auto found = std::find(values.begin(), values.end(), primary.material);
        const int current = found == values.end()
            ? 0 : static_cast<int>(found - values.begin());
        const int next = (current + direction + static_cast<int>(values.size())) %
                         static_cast<int>(values.size());
        history.Record(project);
        for (int index : indices)
            project.parts[static_cast<size_t>(index)].material = values[static_cast<size_t>(next)];
        SetNotice("Material: " + values[static_cast<size_t>(next)]);
    }

    void CycleTexture(StudioProject& project, int direction)
    {
        std::vector<int> indices = SelectedSorted(project);
        if (indices.empty())
            return;
        const int primaryIndex = selected >= 0 && selected < static_cast<int>(project.parts.size())
            ? selected : indices.back();
        const StudioPart& primary = project.parts[static_cast<size_t>(primaryIndex)];
        const std::vector<std::string>& values = Textures();
        auto found = std::find(values.begin(), values.end(), primary.texture);
        const int current = found == values.end()
            ? 0 : static_cast<int>(found - values.begin());
        const int next = (current + direction + static_cast<int>(values.size())) %
                         static_cast<int>(values.size());
        history.Record(project);
        for (int index : indices)
            project.parts[static_cast<size_t>(index)].texture = values[static_cast<size_t>(next)];
        SetNotice("Texture: " + values[static_cast<size_t>(next)]);
    }

    bool Button(Hud& hud, float x, float y, float w, float h, const std::string& label,
                bool on = false, ui::Tone tone = ui::Tone::Normal)
    {
        const bool over = mouse.x >= x && mouse.x <= x + w && mouse.y >= y && mouse.y <= y + h;
        ui::Button(hud, x, y, w, h, label, over, tone, on, 13.0f * ui,
                   std::min(9.0f * ui, h * 0.5f));
        return over && click;
    }

    // Left-aligned row used by the Explorer and Prefabs lists (keeps long names readable).
    bool RowButton(Hud& hud, float x, float y, float w, float h, const std::string& label, bool on)
    {
        const bool over = mouse.x >= x && mouse.x <= x + w && mouse.y >= y && mouse.y <= y + h;
        ui::Button(hud, x, y, w, h, "", over, ui::Tone::Normal, on, 12.0f * ui,
                   7.0f * ui);
        std::string shown = label;
        while (shown.size() > 1 && hud.TextWidth(shown, 12.5f * ui) > w - 14.0f * ui)
            shown.pop_back();
        hud.DrawText(shown, x + 8.0f * ui, y + (h - 12.5f * ui) * 0.5f, 12.5f * ui,
                     on ? ui::text : (over ? ui::text : ui::textSoft));
        return over && click;
    }

    bool Project(const glm::vec3& p, glm::vec2& out) const
    {
        const glm::vec4 c = vp * glm::vec4(p, 1);
        if (c.w < 0.1f) return false;
        out = {(c.x / c.w + 1) * 0.5f * screen.x, (1 - c.y / c.w) * 0.5f * screen.y};
        return true;
    }

    // Draws a line out of small squares and returns the mouse's distance to it
    float Line(Hud& hud, glm::vec2 a, glm::vec2 b, const glm::vec3& color) const
    {
        const glm::vec2 d = b - a;
        const int steps = std::clamp(static_cast<int>(glm::length(d) / 2), 1, 600);
        for (int i = 0; i <= steps; ++i)
        {
            const glm::vec2 p = a + d * (static_cast<float>(i) / steps);
            hud.Rect(p.x - 1.5f * ui, p.y - 1.5f * ui, 3 * ui, 3 * ui, color);
        }
        const float t = std::clamp(glm::dot(mouse - a, d) / std::max(1.0f, glm::dot(d, d)), 0.0f, 1.0f);
        return glm::length(mouse - a - d * t);
    }
};
