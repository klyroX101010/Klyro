#pragma once

#include <string>
#include <glm/glm.hpp>

#include "Shader.h"

class Sky
{
public:
    explicit Sky(const std::string& assetDir);
    ~Sky();

    Sky(const Sky&) = delete;
    Sky& operator=(const Sky&) = delete;

    bool IsValid() const { return m_Shader.IsValid(); }

    // Draws the sky behind everything. Call it right after clearing the screen.
    void Draw(const glm::mat4& view, const glm::mat4& projection,
              const glm::vec3& toSun, float time) const;

    // Colours 
    glm::vec3 zenithColor{0.24f, 0.45f, 0.82f};    // straight up its deep blue
    glm::vec3 midColor{0.42f, 0.62f, 0.92f};       // halfway up its blue
    glm::vec3 horizonColor{0.72f, 0.85f, 0.97f};   // at the horizon its pale blue
    glm::vec3 sunColor{1.0f, 0.84f, 0.52f};        // sun disc glow and sunlight
    float sunSize = 2.2f;       // the radius of the sun disc, in degrees

private:
    Shader m_Shader;
    unsigned int m_VAO = 0;
};
