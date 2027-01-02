#include "ShadowMap.h"

#include <glad/glad.h>
#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <iostream>

ShadowMap::ShadowMap(int size, float extent, float depthRange)
    : m_Size(size), m_Extent(extent), m_DepthRange(depthRange)
{
    // The texture that will hold the sun's view of the world (depth only)
    glGenTextures(1, &m_Depth);
    glBindTexture(GL_TEXTURE_2D, m_Depth);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[4] = { 1.0f, 1.0f, 1.0f, 1.0f };   // outside the map = "far away" = lit
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);

    // A framebuffer that draws into that texture instead of the screen
    glGenFramebuffers(1, &m_Fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_Fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_Depth, 0);
    glDrawBuffer(GL_NONE);   // no colour output, depth only
    glReadBuffer(GL_NONE);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        std::cerr << "Shadow map framebuffer is incomplete\n";
        glDeleteFramebuffers(1, &m_Fbo);
        glDeleteTextures(1, &m_Depth);
        m_Fbo = 0;
        m_Depth = 0;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

ShadowMap::~ShadowMap()
{
    if (m_Fbo) glDeleteFramebuffers(1, &m_Fbo);
    if (m_Depth) glDeleteTextures(1, &m_Depth);
}

glm::mat4 ShadowMap::Update(const glm::vec3& center, const glm::vec3& toSun) const
{
    glm::vec3 dir = glm::normalize(toSun);
    glm::vec3 up = std::abs(dir.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);

    // the suns camera far away along the sun direction looking at the origin
    glm::mat4 view = glm::lookAt(dir * 100.0f, glm::vec3(0.0f), up);

    // where the centre of interest is and as seen from the sun
    glm::vec3 c = glm::vec3(view * glm::vec4(center, 1.0f));

    // snap to whole shadow-map pixels so shadows don't shimmer as you walk
    float texel = (2.0f * m_Extent) / static_cast<float>(m_Size);
    c.x = std::floor(c.x / texel) * texel;
    c.y = std::floor(c.y / texel) * texel;

    // Orthographic: the sun is so far away that its rays are parallel
    glm::mat4 projection = glm::ortho(c.x - m_Extent, c.x + m_Extent,
                                      c.y - m_Extent, c.y + m_Extent,
                                      -c.z - m_DepthRange, -c.z + m_DepthRange);
    return projection * view;
}

bool ShadowMap::SetResolution(int size)
{
    if (size < 512 || size > 8192)
    {
        std::cerr << "Unsupported shadow map resolution: " << size << '\n';
        return false;
    }
    GLint maxTextureSize = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize);
    if (size > maxTextureSize)
    {
        std::cerr << "Shadow map resolution exceeds the device limit: "
                  << size << " > " << maxTextureSize << '\n';
        return false;
    }
    if (size == m_Size)
        return true;

    unsigned int depth = 0;
    unsigned int fbo = 0;
    glGenTextures(1, &depth);
    if (depth == 0)
    {
        std::cerr << "Could not allocate shadow map texture\n";
        return false;
    }

    glBindTexture(GL_TEXTURE_2D, depth);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);

    glGenFramebuffers(1, &fbo);
    if (fbo == 0)
    {
        glDeleteTextures(1, &depth);
        glBindTexture(GL_TEXTURE_2D, 0);
        std::cerr << "Could not allocate shadow map framebuffer\n";
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_2D, depth, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool complete =
        glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (!complete)
    {
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &depth);
        std::cerr << "Shadow map framebuffer is incomplete at resolution "
                  << size << '\n';
        return false;
    }

    glDeleteFramebuffers(1, &m_Fbo);
    glDeleteTextures(1, &m_Depth);
    m_Fbo = fbo;
    m_Depth = depth;
    m_Size = size;
    return true;
}

void ShadowMap::BeginPass() const
{
    glBindFramebuffer(GL_FRAMEBUFFER, m_Fbo);
    glViewport(0, 0, m_Size, m_Size);
    glClear(GL_DEPTH_BUFFER_BIT);

    // pushes depth very slightly away which prevents, shadow acne 
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
}

void ShadowMap::EndPass(int width, int height) const
{
    glDisable(GL_POLYGON_OFFSET_FILL);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
}

void ShadowMap::BindTexture(unsigned int unit) const
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, m_Depth);
}