#pragma once
// Short animated intro shown once when the Klyro client starts:
// a drifting grid, a pulsing logo tile, the Klyro wordmark, a tagline
// and a loading bar, then a fade into the normal screen.
#include <algorithm>
#include <cmath>
#include <string>

#include "../Rendering/Hud.h"
#include "UiKit.h"

class WelcomeAnimation
{
public:
    static constexpr float kFadeStart = 2.75f;   // seconds after start when the fade begins
    static constexpr float kEnd = 3.40f;         // seconds after start when the intro is over

    bool Active() const { return m_Active; }

    // Advances the intro. Returns true while the intro still owns the frame.
    // `now` is the GLFW clock in seconds. `skip` jumps straight to the fade out.
    bool Update(double now, bool skip)
    {
        if (!m_Active)
            return false;
        if (m_StartTime < 0.0)
            m_StartTime = now;
        m_Elapsed = static_cast<float>(now - m_StartTime);
        if (skip && m_Elapsed < kFadeStart)
            m_Elapsed = kFadeStart;
        if (m_Elapsed >= kEnd)
        {
            m_Active = false;
            return false;
        }
        return true;
    }

    void Draw(Hud& hud, int width, int height, const std::string& version = {}) const
    {
        const float w = static_cast<float>(width);
        const float h = static_cast<float>(height);
        const float ui = h / 720.0f;
        const float cx = w * 0.5f;
        const float cy = h * 0.5f;
        const float t = m_Elapsed;
        const float fade = 1.0f - Clamp01((t - kFadeStart) / (kEnd - kFadeStart));

        // Backdrop.
        hud.Rect(0.0f, 0.0f, w, h, ui::bg, 1.0f);

        // Soft accent glow behind the logo.
        const float appear = Clamp01(t / 0.5f);
        hud.Rect(cx - 330.0f * ui, cy - 240.0f * ui, 660.0f * ui, 460.0f * ui,
                 ui::accent, 0.075f * appear * fade, 230.0f * ui);

        // Drifting grid lines.
        const float gridSize = 56.0f * ui;
        const float drift = std::fmod(t * 10.0f * ui, gridSize);
        for (float x = -gridSize + drift; x < w + gridSize; x += gridSize)
            hud.Rect(x, 0.0f, 1.0f, h, ui::accent, 0.05f * appear * fade);
        for (float y = -gridSize + drift; y < h + gridSize; y += gridSize)
            hud.Rect(0.0f, y, w, 1.0f, ui::accent, 0.05f * appear * fade);

        // Logo tile.
        const float logoCy = cy - 86.0f * ui;
        const float tileIn = Clamp01((t - 0.08f) / 0.55f);
        const float tileSize = 100.0f * ui * EaseOutBack(tileIn);
        const float tileAlpha = Clamp01(tileIn * 2.0f) * fade;

        // Expanding pulse rings around the logo.
        for (int i = 0; i < 2; ++i)
        {
            const float ringStart = 0.35f + i * 0.45f;
            if (t < ringStart)
                continue;
            const float phase = std::fmod(t - ringStart, 1.6f) / 1.6f;
            const float ringSize = (104.0f + phase * 140.0f) * ui;
            const float ringAlpha = (1.0f - phase) * 0.28f * fade;
            hud.Rect(cx - ringSize * 0.5f, logoCy - ringSize * 0.5f,
                     ringSize, ringSize, ui::accent, ringAlpha, ringSize * 0.30f);
        }

        if (tileSize > 0.5f)
        {
            hud.Rect(cx - tileSize * 0.5f, logoCy - tileSize * 0.5f, tileSize, tileSize,
                     ui::accent, tileAlpha, tileSize * 0.28f);

            // The Klyro "K" mark, drawn as three strokes inside the tile.
            const float kSize = tileSize * 0.56f;
            const float left = cx - kSize * 0.5f;
            const float top = logoCy - kSize * 0.5f;
            const float thick = std::max(2.0f, kSize * 0.11f);
            const glm::vec3 white(1.0f);
            auto L = [&](float x1, float y1, float x2, float y2)
            {
                hud.DrawLine(glm::vec2(left + x1 * kSize, top + y1 * kSize),
                             glm::vec2(left + x2 * kSize, top + y2 * kSize),
                             thick, white, tileAlpha);
            };
            L(0.25f, 0.17f, 0.25f, 0.83f);
            L(0.25f, 0.50f, 0.75f, 0.17f);
            L(0.42f, 0.62f, 0.75f, 0.83f);
        }

        // Wordmark, one letter at a time.
        const std::string word = "KLYRO";
        const float titleSize = 60.0f * ui;
        const float gap = titleSize * 0.10f;
        float totalWidth = gap * static_cast<float>(word.size() - 1);
        for (char c : word)
            totalWidth += hud.TextWidth(std::string(1, c), titleSize);
        float cursor = cx - totalWidth * 0.5f;
        for (size_t i = 0; i < word.size(); ++i)
        {
            const std::string letter(1, word[i]);
            const float letterWidth = hud.TextWidth(letter, titleSize);
            const float p = Clamp01((t - (0.50f + static_cast<float>(i) * 0.085f)) / 0.42f);
            const float letterAlpha = Clamp01(p * 1.4f) * fade;
            const float rise = (1.0f - EaseOutCubic(p)) * 28.0f * ui;
            if (letterAlpha > 0.0f)
            {
                hud.DrawText(letter, cursor, cy + 14.0f * ui + rise, titleSize,
                             ui::text, letterAlpha);
            }
            cursor += letterWidth + gap;
        }

        // Tagline.
        const float tagIn = Clamp01((t - 1.15f) / 0.5f);
        if (tagIn > 0.0f)
        {
            hud.DrawTextCentered("PLAY WORLDS. CREATE WHAT'S NEXT.",
                                 cx, cy + 98.0f * ui + (1.0f - EaseOutCubic(tagIn)) * 10.0f * ui,
                                 13.0f * ui, ui::textSoft, tagIn * fade);
        }

        // Loading bar.
        const float barWidth = 220.0f * ui;
        const float barHeight = 4.0f * ui;
        const float barX = cx - barWidth * 0.5f;
        const float barY = cy + 142.0f * ui;
        const float barIn = Clamp01((t - 0.30f) / 0.3f);
        if (barIn > 0.0f)
        {
            hud.Rect(barX, barY, barWidth, barHeight, ui::accentSoft, 0.85f * barIn * fade,
                     barHeight * 0.5f);
            const float progress = EaseInOutCubic(Clamp01((t - 0.35f) / (kFadeStart - 0.35f)));
            const float fillWidth = barHeight + (barWidth - barHeight) * progress;
            hud.Rect(barX, barY, fillWidth, barHeight, ui::accent, barIn * fade,
                     barHeight * 0.5f);
        }

        // Version line at the bottom.
        if (!version.empty())
        {
            const float versionIn = Clamp01((t - 1.40f) / 0.4f);
            if (versionIn > 0.0f)
            {
                hud.DrawTextCentered("KLYRO CLIENT  V" + version,
                                     cx, h - 46.0f * ui, 10.0f * ui,
                                     ui::faint, versionIn * fade);
            }
        }

        // Skip hint at the top right.
        const float hintIn = Clamp01((t - 1.6f) / 0.4f);
        if (hintIn > 0.0f)
        {
            hud.DrawText("CLICK OR PRESS ANY KEY TO SKIP",
                         w - 32.0f * ui - hud.TextWidth("CLICK OR PRESS ANY KEY TO SKIP", 10.0f * ui),
                         h - 46.0f * ui, 10.0f * ui, ui::faint, hintIn * fade * 0.9f);
        }
    }

private:
    static float Clamp01(float value)
    {
        return std::clamp(value, 0.0f, 1.0f);
    }

    static float EaseOutCubic(float value)
    {
        const float clamped = Clamp01(value);
        const float inv = 1.0f - clamped;
        return 1.0f - inv * inv * inv;
    }

    static float EaseInOutCubic(float value)
    {
        const float clamped = Clamp01(value);
        return clamped < 0.5f
            ? 4.0f * clamped * clamped * clamped
            : 1.0f - std::pow(-2.0f * clamped + 2.0f, 3.0f) * 0.5f;
    }

    static float EaseOutBack(float value)
    {
        const float clamped = Clamp01(value);
        const float c1 = 1.70158f;
        const float c3 = c1 + 1.0f;
        const float inv = clamped - 1.0f;
        return 1.0f + c3 * inv * inv * inv + c1 * inv * inv;
    }

    bool m_Active = true;
    double m_StartTime = -1.0;
    float m_Elapsed = 0.0f;
};
