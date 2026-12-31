#include "Mesh.h"

#include <glad/glad.h>
#include <cstddef>

Mesh::Mesh(const std::vector<Vertex>& vertices, const std::vector<unsigned int>& indices)
    : m_IndexCount(static_cast<int>(indices.size()))
{
    glGenVertexArrays(1, &m_VAO);
    glGenBuffers(1, &m_VBO);
    glGenBuffers(1, &m_EBO);

    glBindVertexArray(m_VAO);

    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(Vertex), vertices.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_EBO);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(unsigned int), indices.data(), GL_STATIC_DRAW);

    // 0 = position, 1 = normal, 2 = uv, 3 = tangent (matches the vertex shader)
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, position));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, uv));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)offsetof(Vertex, tangent));

    glBindVertexArray(0);
}

Mesh::~Mesh()
{
    glDeleteVertexArrays(1, &m_VAO);
    glDeleteBuffers(1, &m_VBO);
    glDeleteBuffers(1, &m_EBO);
}

void Mesh::Draw() const
{
    glBindVertexArray(m_VAO);
    glDrawElements(GL_TRIANGLES, m_IndexCount, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
}

std::unique_ptr<Mesh> Mesh::CreatePlane(float h, float uvTiles)
{
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const glm::vec4 tangent(1.0f, 0.0f, 0.0f, 1.0f);

    std::vector<Vertex> vertices = {
        { {-h, 0.0f, -h}, up, {0.0f,    0.0f},    tangent },
        { { h, 0.0f, -h}, up, {uvTiles, 0.0f},    tangent },
        { { h, 0.0f,  h}, up, {uvTiles, uvTiles}, tangent },
        { {-h, 0.0f,  h}, up, {0.0f,    uvTiles}, tangent },
    };
    std::vector<unsigned int> indices = { 0, 2, 1, 0, 3, 2 };
    return std::make_unique<Mesh>(vertices, indices);
}

std::unique_ptr<Mesh> Mesh::CreateCube()
{
    struct Face { glm::vec3 n, u, v; };
    const Face faces[6] = {
        { { 1, 0, 0}, {0, 1, 0}, {0, 0, 1} },
        { {-1, 0, 0}, {0, 1, 0}, {0, 0, 1} },
        { { 0, 1, 0}, {1, 0, 0}, {0, 0, 1} },
        { { 0,-1, 0}, {1, 0, 0}, {0, 0, 1} },
        { { 0, 0, 1}, {1, 0, 0}, {0, 1, 0} },
        { { 0, 0,-1}, {1, 0, 0}, {0, 1, 0} },
    };

    std::vector<Vertex> vertices;
    std::vector<unsigned int> indices;

    for (const Face& f : faces)
    {
        unsigned int start = static_cast<unsigned int>(vertices.size());
        glm::vec3 c = f.n * 0.5f;
        glm::vec4 tangent(f.u, 1.0f);
        vertices.push_back({ c - f.u * 0.5f - f.v * 0.5f, f.n, {0.0f, 0.0f}, tangent });
        vertices.push_back({ c + f.u * 0.5f - f.v * 0.5f, f.n, {1.0f, 0.0f}, tangent });
        vertices.push_back({ c + f.u * 0.5f + f.v * 0.5f, f.n, {1.0f, 1.0f}, tangent });
        vertices.push_back({ c - f.u * 0.5f + f.v * 0.5f, f.n, {0.0f, 1.0f}, tangent });
        indices.insert(indices.end(), { start, start + 1, start + 2, start, start + 2, start + 3 });
    }

    return std::make_unique<Mesh>(vertices, indices);
}