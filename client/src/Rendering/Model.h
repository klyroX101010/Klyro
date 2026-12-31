#pragma once

#include <memory>
#include <string>
#include <vector>
#include <glm/glm.hpp>

#include "Material.h"
#include "Mesh.h"

class Shader;

struct ModelPart
{
    std::unique_ptr<Mesh> mesh;   // can be null when loaded with materialsOnly
    Material material;
    std::string path;             // lower-case names of the part's node and its parents
};

// Moves every part whose path contains `name` by `matrix`, in the model's own space.
// This is how the pieces of an asset (a slide, a magazine) get animated.
struct NodeTransform
{
    std::string name;
    glm::mat4 matrix;
};

class Model
{
public:
    // materialsOnly = true: read only the first material (and its textures), no geometry.
    static std::unique_ptr<Model> Load(const std::string& path, bool materialsOnly = false);

    void Draw(const Shader& shader, const glm::mat4& transform) const;
    void Draw(const Shader& shader, const glm::mat4& transform,
              const std::vector<NodeTransform>& nodeTransforms) const;
    void DrawDepth(const Shader& shader, const glm::mat4& transform) const;

    const ModelPart* GetPart(size_t index) const
    {
        return index < m_Parts.size() ? &m_Parts[index] : nullptr;
    }

    glm::vec3 GetMin() const { return m_Min; }
    glm::vec3 GetMax() const { return m_Max; }

private:
    std::vector<ModelPart> m_Parts;
    glm::vec3 m_Min{0.0f};
    glm::vec3 m_Max{0.0f};
};