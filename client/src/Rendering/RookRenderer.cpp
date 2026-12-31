#include "Rendering/RookRenderer.h"

#include <glad/glad.h>

#include "Rendering/Camera.h"
#include "Rendering/rook_bridge.h"

#include <algorithm>
#include <array>

namespace
{
    const char* BlitVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPosition;
out vec2 vUv;
void main()
{
    vUv = vec2(aPosition.x, 1.0 - aPosition.y);
    gl_Position = vec4(aPosition * 2.0 - 1.0, 0.0, 1.0);
}
)";

    const char* BlitFragmentShader = R"(#version 330 core
uniform sampler2D frame;
in vec2 vUv;
out vec4 FragColor;
void main()
{
    FragColor = texture(frame, vUv);
}
)";

    unsigned int CompileShader(GLenum type, const char* source)
    {
        const unsigned int shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint ok = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok != GL_TRUE)
        {
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    KlyroRookVec3 ToVec3(const glm::vec3& v)
    {
        return KlyroRookVec3{ v.x, v.y, v.z };
    }
}

RookAvatar MakeRookAvatar(const Character& character, const glm::vec3& feetPosition,
                          float headAlpha)
{
    RookAvatar avatar;
    avatar.feet = feetPosition;
    avatar.yaw = character.FacingYaw();
    avatar.shirt = character.ShirtColor();
    avatar.walkPhase = character.RunPhase();
    avatar.walkAmount = character.WalkBlend();
    avatar.airAmount = character.AirBlend();
    avatar.headAlpha = headAlpha;
    return avatar;
}

int RookRenderer::MaterialFromName(const std::string& name)
{
    if (name == "Metal")
        return KLYRO_ROOK_MATERIAL_METAL;
    if (name == "Neon")
        return KLYRO_ROOK_MATERIAL_NEON;
    if (name == "Rubber")
        return KLYRO_ROOK_MATERIAL_RUBBER;
    if (name == "Wood")
        return KLYRO_ROOK_MATERIAL_WOOD;
    if (name == "Stone")
        return KLYRO_ROOK_MATERIAL_STONE;
    if (name == "Glass")
        return KLYRO_ROOK_MATERIAL_GLASS;
    return KLYRO_ROOK_MATERIAL_PLASTIC;
}

RookRenderer::RookRenderer() = default;

RookRenderer::~RookRenderer()
{
    Shutdown();
}

bool RookRenderer::Initialize()
{
    Shutdown();
    m_Error.clear();

    const unsigned int vertex = CompileShader(GL_VERTEX_SHADER, BlitVertexShader);
    const unsigned int fragment = CompileShader(GL_FRAGMENT_SHADER, BlitFragmentShader);
    if (vertex == 0 || fragment == 0)
    {
        if (vertex != 0)
            glDeleteShader(vertex);
        if (fragment != 0)
            glDeleteShader(fragment);
        m_Error = "Rook presenter shader failed to compile";
        return false;
    }
    m_Program = glCreateProgram();
    glAttachShader(m_Program, vertex);
    glAttachShader(m_Program, fragment);
    glLinkProgram(m_Program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(m_Program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE)
    {
        glDeleteProgram(m_Program);
        m_Program = 0;
        m_Error = "Rook presenter shader failed to link";
        return false;
    }

    const float quad[] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        1.0f, 1.0f,
        0.0f, 0.0f,
        1.0f, 1.0f,
        0.0f, 1.0f,
    };
    glGenVertexArrays(1, &m_Vao);
    glGenBuffers(1, &m_Vbo);
    glBindVertexArray(m_Vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_Vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);

    glGenTextures(1, &m_Texture);
    glBindTexture(GL_TEXTURE_2D, m_Texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_Renderer = klyro_rook_renderer_create();
    if (m_Renderer == nullptr)
    {
        const char* error = klyro_rook_last_error();
        m_Error = error != nullptr ? error : "Rook renderer unavailable";
    }
    m_TextureWidth = 0;
    m_TextureHeight = 0;
    return true;
}

void RookRenderer::Shutdown()
{
    if (m_Renderer != nullptr)
    {
        klyro_rook_renderer_destroy(m_Renderer);
        m_Renderer = nullptr;
    }
    if (m_Texture != 0)
    {
        glDeleteTextures(1, &m_Texture);
        m_Texture = 0;
    }
    if (m_Vbo != 0)
    {
        glDeleteBuffers(1, &m_Vbo);
        m_Vbo = 0;
    }
    if (m_Vao != 0)
    {
        glDeleteVertexArrays(1, &m_Vao);
        m_Vao = 0;
    }
    if (m_Program != 0)
    {
        glDeleteProgram(m_Program);
        m_Program = 0;
    }
    m_TextureWidth = 0;
    m_TextureHeight = 0;
}

bool RookRenderer::RenderFrame(const Camera& camera, const std::vector<RookBlock>& blocks,
                               const std::vector<RookAvatar>& avatars, double timeSeconds,
                               int viewportX, int viewportY, int width, int height)
{
    if (!IsAvailable() || width <= 0 || height <= 0)
        return false;

    std::vector<KlyroRookBlock> rookBlocks;
    rookBlocks.reserve(blocks.size());
    for (const RookBlock& block : blocks)
    {
        KlyroRookBlock out{};
        out.position = ToVec3(block.position);
        out.size = ToVec3(block.size);
        out.rotation_degrees = ToVec3(block.rotationDegrees);
        out.color = ToVec3(block.color);
        out.alpha = block.alpha;
        out.material = block.material;
        out.shape = block.shape;
        rookBlocks.push_back(out);
    }

    std::vector<KlyroRookAvatar> rookAvatars;
    rookAvatars.reserve(avatars.size());
    for (const RookAvatar& avatar : avatars)
    {
        KlyroRookAvatar out{};
        out.feet = ToVec3(avatar.feet);
        out.yaw = avatar.yaw;
        out.shirt = ToVec3(avatar.shirt);
        out.pants = ToVec3(avatar.pants);
        out.skin = ToVec3(avatar.skin);
        out.walk_phase = avatar.walkPhase;
        out.walk_amount = avatar.walkAmount;
        out.air_amount = avatar.airAmount;
        out.head_alpha = avatar.headAlpha;
        rookAvatars.push_back(out);
    }

    const glm::vec3 target = camera.position + camera.Forward();
    const int rendered = klyro_rook_renderer_render(
        m_Renderer, width, height,
        ToVec3(camera.position), ToVec3(target), camera.fov,
        static_cast<float>(timeSeconds),
        rookBlocks.empty() ? nullptr : rookBlocks.data(),
        static_cast<int>(rookBlocks.size()),
        rookAvatars.empty() ? nullptr : rookAvatars.data(),
        static_cast<int>(rookAvatars.size()));
    if (rendered == 0)
    {
        const char* error = klyro_rook_last_error();
        m_Error = error != nullptr ? error : "Rook render failed";
        return false;
    }

    int frameWidth = 0;
    int frameHeight = 0;
    const unsigned char* pixels =
        klyro_rook_renderer_pixels(m_Renderer, &frameWidth, &frameHeight);
    if (pixels == nullptr || frameWidth <= 0 || frameHeight <= 0)
    {
        m_Error = "Rook renderer returned no pixels";
        return false;
    }

    glBindTexture(GL_TEXTURE_2D, m_Texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (frameWidth != m_TextureWidth || frameHeight != m_TextureHeight)
    {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, frameWidth, frameHeight, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        m_TextureWidth = frameWidth;
        m_TextureHeight = frameHeight;
    }
    else
    {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frameWidth, frameHeight,
                        GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }

    glViewport(viewportX, viewportY, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glUseProgram(m_Program);
    const int location = glGetUniformLocation(m_Program, "frame");
    if (location >= 0)
        glUniform1i(location, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_Texture);
    glBindVertexArray(m_Vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glEnable(GL_DEPTH_TEST);
    m_Error.clear();
    return true;
}
