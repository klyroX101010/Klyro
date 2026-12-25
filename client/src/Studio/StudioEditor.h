#pragma once
// Full-screen 3D studio. Include after Window, Hud, Camera and StudioProject.
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

#include "StudioHistory.h"
#include "../UI/UiKit.h"

struct StudioEditor
{
    enum class Action { None, Save, SaveAndExit, Load, Publish, PlayTest, Exit };
    bool active = false;
    Camera camera;
    StudioProject saved;                 // restored by "Leave without saving"
    int selected = -1;

    void MarkSaved(const StudioProject& p) { saved = p; }
    void MarkLoaded(const StudioProject& p)
    {
        saved = p;
        history.Reset();
        dragHistoryRecorded = false;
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
                 const std::function<void(const Camera&)>& drawScene)
    {
        if (!active)
        {
            active = true; saved = project; selected = -1; popup = 0; drag = -1;
            history.Reset();
            camera.position = {8, 8, 12}; camera.yaw = -124; camera.pitch = -28;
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
        if (selected >= count()) selected = -1;
        auto addObject = [&](const std::string& kind)
        {
            if (count() >= 256)
                return;
            history.Record(project);
            int suffix = 1;
            std::string name;
            do name = kind + std::to_string(suffix++);
            while (std::any_of(project.parts.begin(), project.parts.end(),
                               [&](const StudioPart& part) { return part.name == name; }));

            const glm::vec3 at = camera.position + camera.Forward() * 10.0f;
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
            selected = count() - 1;
        };

        const bool controlDown =
            window.IsKeyDown(GLFW_KEY_LEFT_CONTROL) ||
            window.IsKeyDown(GLFW_KEY_RIGHT_CONTROL);
        const bool undoDown = controlDown && window.IsKeyDown(GLFW_KEY_Z);
        const bool redoDown = controlDown && window.IsKeyDown(GLFW_KEY_Y);
        const bool copyDown = controlDown && window.IsKeyDown(GLFW_KEY_C);
        const bool pasteDown = controlDown && window.IsKeyDown(GLFW_KEY_V);
        if (undoDown && !undoWasDown)
        {
            if (history.Undo(project))
            {
                selected = -1;
                drag = -1;
            }
        }
        if (redoDown && !redoWasDown)
        {
            if (history.Redo(project))
            {
                selected = -1;
                drag = -1;
            }
        }
        if (copyDown && !copyWasDown)
            history.Copy(project, selected);
        if (pasteDown && !pasteWasDown && history.CanPaste(project))
        {
            history.Record(project);
            selected = history.Paste(project);
        }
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
        if (!window.IsMouseButtonDown(GLFW_MOUSE_BUTTON_LEFT) || popup) drag = -1;
        if (selected >= 0 && mode > 0)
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
                    screenAxis = (end - centre) / len;   // pixels per world unit
                    startAngle = std::atan2(mouse.y - centre.y, mouse.x - centre.x);
                    turnSign = glm::dot(spin[a], camera.position - p.position) > 0 ? -1.0f : 1.0f;
                }
            }
            if (drag >= 0 && mode == 1 && glm::dot(screenAxis, screenAxis) > 1)
            {
                float value = startValue + glm::dot(mouse - startMouse, screenAxis) /
                    glm::dot(screenAxis, screenAxis);
                if (snapEnabled)
                    value = std::round(value / snapSize) * snapSize;
                value = std::clamp(value, -10000.0f, 10000.0f);
                if (value != p.position[drag])
                {
                    if (!dragHistoryRecorded)
                    {
                        history.Record(project);
                        dragHistoryRecorded = true;
                    }
                    p.position[drag] = value;
                }
            }
            if (drag >= 0 && mode == 2)
            {
                const float value = std::fmod(startValue + turnSign * glm::degrees(
                    std::atan2(mouse.y - centre.y, mouse.x - centre.x) - startAngle), 360.0f);
                if (value != p.rotation[drag])
                {
                    if (!dragHistoryRecorded)
                    {
                        history.Record(project);
                        dragHistoryRecorded = true;
                    }
                    p.rotation[drag] = value;
                }
            }
        }

        // ---- Click a part in the 3D view ----
        if (click && !popup && inView && !usedClick && !looking)
        {
            const glm::vec4 farPoint = glm::inverse(vp) *
                glm::vec4(mouse.x / w * 2 - 1, 1 - mouse.y / h * 2, 1, 1);
            const glm::vec3 dir = glm::normalize(glm::vec3(farPoint) / farPoint.w - camera.position);
            float best = 1e9f;
            selected = -1;
            for (int i = 0; i < count(); ++i)
            {
                const StudioPart& p = project.parts[i];
                const glm::mat4 inv = glm::inverse(Rotation(p.rotation));
                const glm::vec3 o(inv * glm::vec4(camera.position - p.position, 0));
                const glm::vec3 d(inv * glm::vec4(dir, 0));
                const glm::vec3 t0 = (-p.size * 0.5f - o) / d, t1 = (p.size * 0.5f - o) / d;
                const glm::vec3 lo = glm::min(t0, t1), hi = glm::max(t0, t1);
                const float in = std::max({lo.x, lo.y, lo.z, 0.0f});
                if (in <= std::min({hi.x, hi.y, hi.z}) && in < best) { best = in; selected = i; }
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
        auto bar = [&](int i, const char* label)
        { return !popup && Button(hud, 8 * ui + i * 112 * ui, toolbarY, 106 * ui, 32 * ui, label); };
        if (bar(0, "Add part")) addObject("Part");
        const bool del = window.IsKeyDown(GLFW_KEY_DELETE);
        if ((bar(1, "Delete") || (del && !delWasDown && !popup)) && selected >= 0)
        {
            history.Record(project);
            project.parts.erase(project.parts.begin() + selected);
            selected = -1;
        }
        delWasDown = del;
        if (bar(2, "Save project")) action = Action::Save;
        if (bar(3, "Load local")) action = Action::Load;
        if (bar(4, "Publish")) popup = 1;
        if (bar(5, "Play test")) action = Action::PlayTest;
        if (bar(6, "Templates")) popup = 4;
        if (bar(6, "Duplicate") && selected >= 0 && count() < 256)
        {
            if (history.Copy(project, selected) && history.CanPaste(project))
            {
                history.Record(project);
                selected = history.Paste(project);
            }
        }
        if (bar(7, snapEnabled ? "Snap: 0.5" : "Snap: Off"))
            snapEnabled = !snapEnabled;
        if (!popup && Button(hud, w - 90 * ui, toolbarY, 82 * ui, 32 * ui, "Exit")) popup = 2;

        hud.DrawText("Toolbox", 14 * ui, top + 14 * ui, 16 * ui, ui::text);
        ui::Divider(hud, 12 * ui, top + 44 * ui, left - 24 * ui);
        hud.DrawText("Modes", 14 * ui, top + 60 * ui, 11 * ui, ui::muted);
        const char* modes[3] = {"Look around (1)", "Move (2)", "Rotate (3)"};
        for (int i = 0; i < 3; ++i)
            if (!popup && Button(hud, 12 * ui, top + (78 + i * 38) * ui, left - 24 * ui,
                                 32 * ui, modes[i], mode == i)) mode = i;
        hud.DrawText("Objects", 14 * ui, top + 208 * ui, 11 * ui, ui::muted);
        if (!popup && Button(hud, 12 * ui, top + 228 * ui, left - 24 * ui, 30 * ui,
                             "Add spawn point"))
            addObject("Spawn");
        if (!popup && Button(hud, 12 * ui, top + 262 * ui, left - 24 * ui, 30 * ui,
                             "Add hazard"))
            addObject("Hazard");
        hud.DrawText("Right mouse: look", 12 * ui, h - 70 * ui, 11 * ui, ui::faint);
        hud.DrawText("WASD fly, Q/E down/up", 12 * ui, h - 50 * ui, 11 * ui, ui::faint);
        hud.DrawText("Ctrl+Z/Y undo/redo, Ctrl+C/V copy/paste",
                     12 * ui, h - 92 * ui, 11 * ui, ui::faint);
        if (!status.empty())
            hud.DrawText(status.substr(0, 90), left + 12 * ui, h - 24 * ui, 12 * ui,
                         ui::textSoft);

        const float x = w - right + 12 * ui;
        hud.DrawText("Explorer", x, top + 14 * ui, 16 * ui, ui::text);
        ui::Divider(hud, x, top + 44 * ui, right - 24 * ui);
        if (mouse.x > w - right && mouse.y < top + 196 * ui && scroll != 0)
            first += scroll > 0 ? -1 : 1;
        first = std::clamp(first, 0, std::max(0, count() - 7));
        for (int i = first; i < count() && i < first + 7; ++i)
            if (RowButton(hud, x, top + (50 + (i - first) * 22) * ui, right - 24 * ui, 20 * ui,
                          project.parts[i].name.substr(0, 30), i == selected) && !popup)
                selected = i;
        if (count() == 0)
            hud.DrawText("No parts yet", x, top + 54 * ui, 12 * ui, ui::faint);

        float y = top + 214 * ui;
        hud.DrawText("Properties", x, y, 16 * ui, ui::text);
        ui::Divider(hud, x, y + 26 * ui, right - 24 * ui);
        y += 38 * ui;
        if (selected >= 0)
        {
            StudioPart& p = project.parts[selected];
            hud.DrawText(p.kind, x, y, 11 * ui, ui::accent);
            y += 20 * ui;
            struct Group { const char* title; glm::vec3* v; float step, lo, hi; };
            const Group groups[] = {{"Position", &p.position, .5f, -10000, 10000},
                                    {"Size", &p.size, .5f, .05f, 1000},
                                    {"Rotation", &p.rotation, 15, -360, 360},
                                    {"Color", &p.color, .1f, 0, 1}};
            for (const Group& g : groups)
            {
                hud.DrawText(g.title, x, y, 11 * ui, ui::muted);
                y += 18 * ui;
                for (int a = 0; a < 3; ++a, y += 21 * ui)
                {
                    char text[32];
                    std::snprintf(text, sizeof(text), "%c  %.2f", "XYZ"[a], (*g.v)[a]);
                    hud.DrawText(text, x, y + 3 * ui, 12.5f * ui, ui::textSoft);
                    float change = 0;
                    if (Button(hud, x + 150 * ui, y, 46 * ui, 19 * ui, "-")) change = -g.step;
                    if (Button(hud, x + 200 * ui, y, 46 * ui, 19 * ui, "+")) change = g.step;
                    if (!popup && change != 0)
                    {
                        history.Record(project);
                        (*g.v)[a] = std::clamp((*g.v)[a] + change, g.lo, g.hi);
                    }
                }
            }
            if (p.kind == "Hazard")
            {
                hud.DrawText("Hazard damage: " + std::to_string(p.damage),
                             x, y + 3 * ui, 12.5f * ui, ui::textSoft);
                float change = 0.0f;
                if (Button(hud, x + 150 * ui, y, 46 * ui, 19 * ui, "-"))
                    change = -1.0f;
                if (Button(hud, x + 200 * ui, y, 46 * ui, 19 * ui, "+"))
                    change = 1.0f;
                if (!popup && change != 0.0f)
                {
                    history.Record(project);
                    p.damage = std::clamp(p.damage + static_cast<int>(change), 1, 100);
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
        else if (popup && popupShown)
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
                if (choice(0, "Obby")) { project = CreateObbyTutorialProject(); selected = -1; popup = 0; }
                if (choice(1, "Racing")) { project = CreateRacingTemplateProject(); selected = -1; popup = 0; }
                if (choice(2, "Showcase")) { project = CreateShowcaseTemplateProject(); selected = -1; popup = 0; }
            }
            else
            {
                if (choice(0, "Save changes", ui::Tone::Primary)) { action = Action::SaveAndExit; popup = 0; }
                if (choice(1, "Leave, don't save", ui::Tone::Danger)) { project = saved; action = Action::Exit; popup = 0; }
                if (choice(2, "Cancel")) popup = 0;
            }
        }
        popupShown = popup != 0;
        hud.End();
        if (action == Action::PlayTest || action == Action::Exit) window.SetCursorCaptured(false);
        return action;
    }

private:
    int mode = 1, popup = 0, drag = -1, first = 0;
    bool click = false, popupShown = false, delWasDown = false, wasLooking = false;
    bool undoWasDown = false, redoWasDown = false;
    bool copyWasDown = false, pasteWasDown = false, dragHistoryRecorded = false;
    bool snapEnabled = false;
    const float snapSize = 0.5f;
    StudioHistory history;
    float loading = 0;
    float ui = 1, startValue = 0, startAngle = 0, turnSign = 1;
    glm::vec2 mouse{0}, startMouse{0}, screenAxis{0}, screen{1};
    glm::mat4 vp{1.0f};

    bool Button(Hud& hud, float x, float y, float w, float h, const std::string& label,
                bool on = false, ui::Tone tone = ui::Tone::Normal)
    {
        const bool over = mouse.x >= x && mouse.x <= x + w && mouse.y >= y && mouse.y <= y + h;
        ui::Button(hud, x, y, w, h, label, over, tone, on, 13.0f * ui,
                   std::min(9.0f * ui, h * 0.5f));
        return over && click;
    }

    // Left-aligned row used by the Explorer list (keeps long part names readable).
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
