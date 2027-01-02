#pragma once

#include <glm/glm.hpp>

class ShadowMap
{
public:
    // half-width of the world area covered (in units)
    // how far the units in front of and behind that area things can cast shadows
    ShadowMap(int size, float extent, float depthRange);
    ~ShadowMap();

    ShadowMap(const ShadowMap&) = delete;
    ShadowMap& operator=(const ShadowMap&) = delete;

    bool IsValid() const { return m_Fbo != 0; }

    // works out the suns camera centred on center
    // turns the world positions into the suns view
    glm::mat4 Update(const glm::vec3& center, const glm::vec3& toSun) const;

    bool SetResolution(int size);
    void BeginPass() const;                       // start drawing into the shadow map
    void EndPass(int width, int height) const;    // go back to the screen
    void BindTexture(unsigned int unit) const;

private:
    unsigned int m_Fbo = 0;
    unsigned int m_Depth = 0;
    int m_Size;
    float m_Extent;
    float m_DepthRange;
};