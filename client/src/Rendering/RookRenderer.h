#pragma once

#include <glm/glm.hpp>

#include <string>
#include <vector>

#include "Scene/Character.h"

class Camera;
struct KlyroRookRenderer;

// One Klyro block handed to Rook's renderer.
struct RookBlock
{
    glm::vec3 position{0.0f};        // center
    glm::vec3 size{1.0f};
    glm::vec3 rotationDegrees{0.0f}; // XYZ Euler, as Studio stores it
    glm::vec3 color{1.0f};
    float alpha = 1.0f;
    int material = 0;                // KlyroRookMaterial
    int shape = 0;                   // KlyroRookShape
};

// One R6 avatar handed to Rook's renderer.
struct RookAvatar
{
    glm::vec3 feet{0.0f};
    float yaw = 0.0f;
    glm::vec3 shirt{0.12f, 0.38f, 0.88f};
    glm::vec3 pants{0.22f, 0.45f, 0.24f};
    glm::vec3 skin{0.96f, 0.78f, 0.16f};
    float walkPhase = 0.0f;
    float walkAmount = 0.0f;
    float airAmount = 0.0f;
    float headAlpha = 1.0f;
};

// Rook's R6 avatar (part sizes and offsets from Rook's rig table) built
// from a Klyro character's animation state.
RookAvatar MakeRookAvatar(const Character& character, const glm::vec3& feetPosition,
                          float headAlpha = 1.0f);

// Renders the 3D world and Rook R6 characters with Rook's wgpu renderer and
// presents each frame into the OpenGL window. The HUD stays on OpenGL.
class RookRenderer
{
public:
    RookRenderer();
    ~RookRenderer();

    RookRenderer(const RookRenderer&) = delete;
    RookRenderer& operator=(const RookRenderer&) = delete;

    // Sets up the GL presenter and Rook's renderer. Returns false when the GL
    // resources fail; when no GPU adapter exists, IsAvailable() stays false
    // and RenderFrame() leaves the cleared background in place.
    bool Initialize();
    void Shutdown();

    bool IsAvailable() const { return m_Renderer != nullptr && m_Program != 0; }
    const std::string& LastError() const { return m_Error; }

    // Renders a frame and blits it into the GL framebuffer at the given pixel
    // rectangle (bottom-left origin, framebuffer coordinates).
    bool RenderFrame(const Camera& camera, const std::vector<RookBlock>& blocks,
                     const std::vector<RookAvatar>& avatars, double timeSeconds,
                     int viewportX, int viewportY, int width, int height);

    static int MaterialFromName(const std::string& name);

private:
    KlyroRookRenderer* m_Renderer = nullptr;
    unsigned int m_Program = 0;
    unsigned int m_Vao = 0;
    unsigned int m_Vbo = 0;
    unsigned int m_Texture = 0;
    int m_TextureWidth = 0;
    int m_TextureHeight = 0;
    std::string m_Error;
};
