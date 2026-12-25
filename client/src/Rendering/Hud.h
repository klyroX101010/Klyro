#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#include "Shader.h"

class Hud
{
public:
    explicit Hud(const std::string& assetDir)
        : m_Shader(assetDir + "/Shaders/hud.vert", assetDir + "/Shaders/hud.frag")
    {
        std::string fontPath = assetDir + "/Fonts/Carlito.ttf";
#ifdef _WIN32
        if (std::filesystem::exists("C:/Windows/Fonts/calibri.ttf"))
            fontPath = "C:/Windows/Fonts/calibri.ttf";
#endif

        std::ifstream fontFile(fontPath, std::ios::binary | std::ios::ate);
        if (fontFile)
        {
            std::streamsize size = fontFile.tellg();
            fontFile.seekg(0, std::ios::beg);
            m_FontData.resize(static_cast<size_t>(size));
            if (fontFile.read(reinterpret_cast<char*>(m_FontData.data()), size))
            {
                m_FontReady = stbtt_InitFont(&m_Font, reinterpret_cast<const unsigned char*>(m_FontData.data()), 0);
            }
        }

        // A unit square (0..1), stretched and moved by the shader for every rectangle
        const float quad[] = { 0.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f };

        glGenVertexArrays(1, &m_VAO);
        glGenBuffers(1, &m_VBO);
        glBindVertexArray(m_VAO);
        glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
        glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
        glBindVertexArray(0);

        glGenVertexArrays(1, &m_TextVAO);
        glGenBuffers(1, &m_TextVBO);
        glBindVertexArray(m_TextVAO);
        glBindBuffer(GL_ARRAY_BUFFER, m_TextVBO);
        glBufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_STREAM_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 3 * sizeof(float),
                              reinterpret_cast<void*>(2 * sizeof(float)));
        glBindVertexArray(0);
    }

    ~Hud()
    {
        glDeleteBuffers(1, &m_TextVBO);
        glDeleteVertexArrays(1, &m_TextVAO);
        glDeleteVertexArrays(1, &m_VAO);
        glDeleteBuffers(1, &m_VBO);
    }

    Hud(const Hud&) = delete;
    Hud& operator=(const Hud&) = delete;

    bool IsValid() const { return m_Shader.IsValid(); }

    void SetVerticalOffset(float offset) { m_VerticalOffset = offset; }

    // Start drawing 2D things on top of the screen
    void Begin(int width, int height)
    {
        m_Width = width;
        m_Height = height;

        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        m_Shader.Bind();
        m_Shader.SetVec3("screenSize", glm::vec3(static_cast<float>(width), static_cast<float>(height), 0.0f));
        m_Shader.SetInt("textMode", 0);
        m_TextMode = false;
        glBindVertexArray(m_VAO);
    }

    void End()
    {
        glBindVertexArray(0);
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
    }

    // Filled rectangles use pixel coordinates from the top-left corner.
    void Rect(float x, float y, float w, float h, const glm::vec3& color,
              float alpha = 1.0f, float radius = 0.0f) const
    {
        DrawRotatedRect(x, y, w, h, color, alpha, radius, 0.0f);
    }

    void DrawLine(const glm::vec2& start, const glm::vec2& end, float thickness,
                  const glm::vec3& color, float alpha = 1.0f) const
    {
        const glm::vec2 delta = end - start;
        const float length = glm::length(delta);
        if (length <= 0.001f)
            return;

        const glm::vec2 center = (start + end) * 0.5f;
        DrawRotatedRect(center.x - length * 0.5f, center.y - thickness * 0.5f,
                        length, thickness, color, alpha, 0.0f,
                        std::atan2(delta.y, delta.x));
    }

    void Panel(float x, float y, float w, float h, const glm::vec3& fill,
               float radius = 12.0f,
               const glm::vec3& border = glm::vec3(0.135f, 0.162f, 0.214f)) const
    {
        Rect(x, y, w, h, border, 1.0f, radius);
        Rect(x + 1.0f, y + 1.0f, w - 2.0f, h - 2.0f, fill, 1.0f,
             std::max(0.0f, radius - 1.0f));
    }

    float TextWidth(const std::string& text, float height) const
    {
        if (!m_FontReady)
            return static_cast<float>(text.length()) * 6.0f * (height / 7.0f);

        const float scale = stbtt_ScaleForPixelHeight(&m_Font, height);
        float width = 0.0f;
        for (size_t i = 0; i < text.size(); ++i)
        {
            const int character = static_cast<unsigned char>(text[i]);
            int advance = 0;
            int bearing = 0;
            stbtt_GetCodepointHMetrics(&m_Font, character, &advance, &bearing);
            if (i > 0)
            {
                width += stbtt_GetCodepointKernAdvance(
                    &m_Font, static_cast<unsigned char>(text[i - 1]), character) * scale;
            }
            width += advance * scale;
        }
        return width;
    }

    // extraGap: pixels the crosshair spreads apart (used for recoil). hit: turns it red.
    void DrawCrosshair(float extraGap, bool hit) const
    {
        const float scale = static_cast<float>(m_Height) / 720.0f;   // keeps the size right on any screen
        const float cx = std::floor(m_Width * 0.5f);
        const float cy = std::floor(m_Height * 0.5f);

        const float thickness = std::max(2.0f, std::round(3.0f * scale));
        const float length = std::max(4.0f, std::round(9.0f * scale));
        const float gap = std::round((4.0f + extraGap) * scale);
        const float outline = std::max(1.0f, std::round(scale));
        const float half = thickness * 0.5f;

        const glm::vec3 color = hit ? glm::vec3(1.0f, 0.25f, 0.25f) : glm::vec3(0.35f, 1.0f, 0.45f);
        const glm::vec3 black(0.0f);

        // x, y, width, height of the four bars: top, bottom, left, right
        const float bars[4][4] = {
            { cx - half,          cy - gap - length, thickness, length },
            { cx - half,          cy + gap,          thickness, length },
            { cx - gap - length,  cy - half,         length,    thickness },
            { cx + gap,           cy - half,         length,    thickness },
        };

        // Outlines first, so one bar's outline never covers another bar
        for (const auto& b : bars)
        {
            Rect(b[0] - outline, b[1] - outline, b[2] + 2.0f * outline, b[3] + 2.0f * outline, black, 0.85f);
        }
        for (const auto& b : bars)
        {
            Rect(b[0], b[1], b[2], b[3], color);
        }
    }

    void DrawText(const std::string& text, float x, float y, float height,
                  const glm::vec3& color, float alpha = 1.0f) const
    {
        if (m_FontReady)
        {
            if (text.empty())
                return;

            const float scale = stbtt_ScaleForPixelHeight(&m_Font, height);
            int ascent = 0, descent = 0, lineGap = 0;
            stbtt_GetFontVMetrics(&m_Font, &ascent, &descent, &lineGap);
            const float baseline = y + m_VerticalOffset + ascent * scale;
            float cursor = x;
            m_TextVertices.clear();
            m_TextVertices.reserve(text.size() * 240);

            for (size_t i = 0; i < text.size(); ++i)
            {
                const unsigned char character = static_cast<unsigned char>(text[i]);
                int advance = 0, leftSideBearing = 0;
                stbtt_GetCodepointHMetrics(&m_Font, character, &advance,
                                           &leftSideBearing);
                if (i > 0)
                {
                    cursor += stbtt_GetCodepointKernAdvance(
                        &m_Font, static_cast<unsigned char>(text[i - 1]),
                        character) * scale;
                }

                int glyphWidth = 0, glyphHeight = 0, xOffset = 0, yOffset = 0;
                unsigned char* bitmap = stbtt_GetCodepointBitmap(
                    &m_Font, scale, scale, character, &glyphWidth, &glyphHeight,
                    &xOffset, &yOffset);
                if (bitmap)
                {
                    for (int row = 0; row < glyphHeight; ++row)
                    {
                        for (int column = 0; column < glyphWidth; ++column)
                        {
                            const unsigned char coverage =
                                bitmap[row * glyphWidth + column];
                            if (coverage <= 16)
                                continue;

                            const float left = cursor + xOffset + column;
                            const float top = baseline + yOffset + row;
                            const float right = left + 1.0f;
                            const float bottom = top + 1.0f;
                            const float opacity = coverage / 255.0f;
                            AppendTextVertex(left, top, opacity);
                            AppendTextVertex(right, top, opacity);
                            AppendTextVertex(right, bottom, opacity);
                            AppendTextVertex(left, top, opacity);
                            AppendTextVertex(right, bottom, opacity);
                            AppendTextVertex(left, bottom, opacity);
                        }
                    }
                    stbtt_FreeBitmap(bitmap, nullptr);
                }

                cursor += advance * scale;
            }

            if (m_TextVertices.empty())
                return;
            if (!m_TextMode)
            {
                m_Shader.SetInt("textMode", 1);
                m_TextMode = true;
            }
            glBindVertexArray(m_TextVAO);
            glBindBuffer(GL_ARRAY_BUFFER, m_TextVBO);
            glBufferData(GL_ARRAY_BUFFER,
                         static_cast<GLsizeiptr>(m_TextVertices.size() * sizeof(float)),
                         m_TextVertices.data(), GL_STREAM_DRAW);
            m_Shader.SetVec3("color", color);
            m_Shader.SetFloat("alpha", alpha);
            glDrawArrays(GL_TRIANGLES, 0,
                         static_cast<GLsizei>(m_TextVertices.size() / 3));
            return;
        }

        static const char* font[][7] = {
            { "01110","10001","10001","11111","10001","10001","10001" }, // A
            { "11110","10001","10001","11110","10001","10001","11110" }, // B
            { "01111","10000","10000","10000","10000","10000","01111" }, // C
            { "11110","10001","10001","10001","10001","10001","11110" }, // D
            { "11111","10000","10000","11110","10000","10000","11111" }, // E
            { "11111","10000","10000","11110","10000","10000","10000" }, // F
            { "01111","10000","10000","10111","10001","10001","01111" }, // G
            { "10001","10001","10001","11111","10001","10001","10001" }, // H
            { "11111","00100","00100","00100","00100","00100","11111" }, // I
            { "00111","00010","00010","00010","10010","10010","01100" }, // J
            { "10001","10010","10100","11000","10100","10010","10001" }, // K
            { "10000","10000","10000","10000","10000","10000","11111" }, // L
            { "10001","11011","10101","10101","10001","10001","10001" }, // M
            { "10001","11001","10101","10011","10001","10001","10001" }, // N
            { "01110","10001","10001","10001","10001","10001","01110" }, // O
            { "11110","10001","10001","11110","10000","10000","10000" }, // P
            { "01110","10001","10001","10001","10101","10010","01101" }, // Q
            { "11110","10001","10001","11110","10100","10010","10001" }, // R
            { "01111","10000","10000","01110","00001","00001","11110" }, // S
            { "11111","00100","00100","00100","00100","00100","00100" }, // T
            { "10001","10001","10001","10001","10001","10001","01110" }, // U
            { "10001","10001","10001","10001","10001","01010","00100" }, // V
            { "10001","10001","10001","10101","10101","10101","01010" }, // W
            { "10001","10001","01010","00100","01010","10001","10001" }, // X
            { "10001","10001","01010","00100","00100","00100","00100" }, // Y
            { "11111","00001","00010","00100","01000","10000","11111" }  // Z
        };

        const float pixel = height / 7.0f;
        float cursor = x;
        for (char raw : text)
        {
            char ch = raw;
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            if (ch == ' ')
            {
                cursor += 6.0f * pixel;
                continue;
            }

            int index = ch >= 'A' && ch <= 'Z' ? ch - 'A' : -1;
            if (index >= 0)
            {
                for (int row = 0; row < 7; ++row)
                {
                    for (int column = 0; column < 5; ++column)
                    {
                        if (font[index][row][column] == '1')
                            Rect(cursor + column * pixel, y + row * pixel, pixel, pixel, color, alpha);
                    }
                }
            }
            cursor += 6.0f * pixel;
        }
    }

    void DrawTextCentered(const std::string& text, float centerX, float y, float height,
                          const glm::vec3& color, float alpha = 1.0f) const
    {
        const float textWidth = TextWidth(text, height);
        DrawText(text, centerX - textWidth * 0.5f, y, height, color, alpha);
    }

    // One digit drawn from seven bars, like a digital clock. x, y = top-left corner, h = digit height.
    void DrawDigit(int digit, float x, float y, float h, const glm::vec3& color, float alpha = 1.0f) const
    {
        static const bool lit[10][7] = {
            {1, 1, 1, 0, 1, 1, 1},
            {0, 0, 1, 0, 0, 1, 0},
            {1, 0, 1, 1, 1, 0, 1},
            {1, 0, 1, 1, 0, 1, 1},
            {0, 1, 1, 1, 0, 1, 0},
            {1, 1, 0, 1, 0, 1, 1},
            {1, 1, 0, 1, 1, 1, 1},
            {1, 0, 1, 0, 0, 1, 0},
            {1, 1, 1, 1, 1, 1, 1},
            {1, 1, 1, 1, 0, 1, 1},
        };
        if (digit < 0 || digit > 9)
        {
            return;
        }

        const float w = h * 0.55f;       // digit width
        const float t = h * 0.14f;       // bar thickness
        const float half = h * 0.5f;

        const float bars[7][4] = {
            { x + t,     y,                   w - 2.0f * t, t },                // top
            { x,         y + t,               t, half - 1.5f * t },             // top-left
            { x + w - t, y + t,               t, half - 1.5f * t },             // top-right
            { x + t,     y + half - 0.5f * t, w - 2.0f * t, t },                // middle
            { x,         y + half + 0.5f * t, t, half - 1.5f * t },             // bottom-left
            { x + w - t, y + half + 0.5f * t, t, half - 1.5f * t },             // bottom-right
            { x + t,     y + h - t,           w - 2.0f * t, t },                // bottom
        };

        for (int i = 0; i < 7; ++i)
        {
            if (lit[digit][i])
            {
                Rect(bars[i][0], bars[i][1], bars[i][2], bars[i][3], color, alpha);
            }
        }
    }

    // A whole number, lined up against rightX. Returns the x where it starts on the left.
    float DrawNumber(int value, float rightX, float y, float h, const glm::vec3& color, float alpha = 1.0f) const
    {
        const std::string text = std::to_string(std::max(value, 0));
        const float w = h * 0.55f;
        const float gap = h * 0.22f;
        const float count = static_cast<float>(text.size());
        const float total = count * w + (count - 1.0f) * gap;
        const float shadow = std::max(1.0f, h * 0.06f);

        float x = rightX - total;
        for (char c : text)
        {
            DrawDigit(c - '0', x + shadow, y + shadow, h, glm::vec3(0.0f), alpha * 0.55f);   // drop shadow
            DrawDigit(c - '0', x, y, h, color, alpha);
            x += w + gap;
        }
        return rightX - total;
    }

private:
    void AppendTextVertex(float x, float y, float coverage) const
    {
        m_TextVertices.push_back(x);
        m_TextVertices.push_back(y);
        m_TextVertices.push_back(coverage);
    }

    void DrawRotatedRect(float x, float y, float w, float h, const glm::vec3& color,
                         float alpha, float radius, float rotation) const
    {
        if (m_TextMode)
        {
            m_Shader.SetInt("textMode", 0);
            m_TextMode = false;
            glBindVertexArray(m_VAO);
        }
        if (m_CurrentRadius != radius)
        {
            m_Shader.SetFloat("radius", radius);
            m_CurrentRadius = radius;
        }
        if (m_CurrentRotation != rotation)
        {
            m_Shader.SetFloat("rectRotation", rotation);
            m_CurrentRotation = rotation;
        }
        m_Shader.SetVec3("rectPos", glm::vec3(x, y + m_VerticalOffset, 0.0f));
        m_Shader.SetVec3("rectSize", glm::vec3(w, h, 0.0f));
        m_Shader.SetVec3("color", color);
        m_Shader.SetFloat("alpha", alpha);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    Shader m_Shader;
    unsigned int m_VAO = 0;
    unsigned int m_VBO = 0;
    unsigned int m_TextVAO = 0;
    unsigned int m_TextVBO = 0;
    int m_Width = 1;
    int m_Height = 1;
    float m_VerticalOffset = 0.0f;
    std::vector<unsigned char> m_FontData;
    mutable std::vector<float> m_TextVertices;
    stbtt_fontinfo m_Font{};
    bool m_FontReady = false;
    mutable bool m_TextMode = false;
    mutable float m_CurrentRadius = -1.0f;
    mutable float m_CurrentRotation = -1.0f;
};
