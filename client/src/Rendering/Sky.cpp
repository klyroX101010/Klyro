#include "Sky.h"

#include <glad/glad.h>

Sky::Sky(const std::string& assetDir)
    : m_Shader(assetDir + "/Shaders/sky.vert", assetDir + "/Shaders/sky.frag")
{
    // openGL insists on a vertex array object, even though this one is empty:
    // the shader makes its own vertices.
    glGenVertexArrays(1, &m_VAO);
}

Sky::~Sky()
{
    glDeleteVertexArrays(1, &m_VAO);
}

void Sky::Draw(const glm::mat4& view, const glm::mat4& projection,
               const glm::vec3& toSun, float time) const
{
    // The sky is the background: no depth test, so it never blocks anything
    glDisable(GL_DEPTH_TEST);

    m_Shader.Bind();
    m_Shader.SetMat4("invProjection", glm::inverse(projection));
    m_Shader.SetMat4("invView", glm::inverse(view));
    m_Shader.SetVec3("sunDir", glm::normalize(toSun));
    m_Shader.SetFloat("time", time);

    m_Shader.SetVec3("zenithColor", zenithColor);
    m_Shader.SetVec3("midColor", midColor);
    m_Shader.SetVec3("horizonColor", horizonColor);
    m_Shader.SetVec3("sunColor", sunColor);
    m_Shader.SetFloat("sunSize", sunSize);

    glBindVertexArray(m_VAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    glEnable(GL_DEPTH_TEST);
}