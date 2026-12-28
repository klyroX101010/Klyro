#pragma once

#include <memory>
#include <glm/glm.hpp>

#include "Texture.h"

class Shader;

struct Material
{
    glm::vec3 color{0.8f};       // tint
    float alpha = 1.0f;
    float specStrength = 0.1f;
    float shininess = 16.0f;
    float checker = 0.0f;        // 1 = world-space checker pattern 
    int pattern = 0;             // Studio texture: 0 none, 1 checker, 2 stripes, 3 bricks, 4 tiles, 5 wood
    float emissive = 0.0f;       // self-light added for Neon parts

    std::shared_ptr<Texture> baseColor;
    std::shared_ptr<Texture> normal;
    std::shared_ptr<Texture> metalRough;  // G = roughness, B = metallic
    bool useOcclusion = false;
        float alphaCutoff = 0.0f;    // pixels more transparent than this are not drawn 

    // Sends this material to the shader and binds its textures
    void Apply(const Shader& shader) const;
};