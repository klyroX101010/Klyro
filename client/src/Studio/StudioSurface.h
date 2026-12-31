#pragma once

#include "StudioProject.h"
#include "../Rendering/Material.h"

// Maps a Studio part's material and texture names to renderer properties.
// The shader draws the texture patterns from the part's UVs.
inline void ApplyStudioSurface(Material& material, const StudioPart& part)
{
    material.color = part.color;
    material.alpha = 1.0f;
    material.emissive = 0.0f;
    if (part.material == "Metal")
    {
        material.specStrength = 0.55f;
        material.shininess = 64.0f;
    }
    else if (part.material == "Neon")
    {
        material.specStrength = 0.04f;
        material.shininess = 10.0f;
        material.emissive = 0.85f;
    }
    else if (part.material == "Rubber")
    {
        material.specStrength = 0.005f;
        material.shininess = 4.0f;
    }
    else if (part.material == "Wood")
    {
        material.specStrength = 0.06f;
        material.shininess = 12.0f;
    }
    else if (part.material == "Stone")
    {
        material.specStrength = 0.08f;
        material.shininess = 18.0f;
    }
    else
    {
        material.specStrength = 0.05f;
        material.shininess = 16.0f;
    }

    if (part.texture == "Checker")
        material.pattern = 1;
    else if (part.texture == "Stripes")
        material.pattern = 2;
    else if (part.texture == "Bricks")
        material.pattern = 3;
    else if (part.texture == "Tiles")
        material.pattern = 4;
    else if (part.texture == "Wood")
        material.pattern = 5;
    else
        material.pattern = 0;
}

inline void ApplyStudioSurface(Material& material, const std::string& materialName,
                               const std::string& textureName, const glm::vec3& color)
{
    StudioPart part;
    part.color = color;
    part.material = materialName;
    part.texture = textureName;
    ApplyStudioSurface(material, part);
}
