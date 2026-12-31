#include "Texture.h"

#include <glad/glad.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <algorithm>
#include <iostream>

std::shared_ptr<Texture> Texture::LoadFromFile(const std::string& path, bool srgb,
                                               bool pixelated, bool clampEdges)
{
    int width = 0, height = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (!pixels)
    {
        std::cerr << "Could not load image: " << path << " (" << stbi_failure_reason() << ")\n";
        return nullptr;
    }
    auto texture = Create(pixels, width, height, srgb, pixelated, clampEdges);
    stbi_image_free(pixels);
    return texture;
}

std::shared_ptr<Texture> Texture::LoadFromMemory(const unsigned char* data, size_t size, bool srgb,
                                                 bool pixelated, bool clampEdges)
{
    int width = 0, height = 0, channels = 0;
    unsigned char* pixels = stbi_load_from_memory(data, static_cast<int>(size), &width, &height, &channels, 4);
    if (!pixels)
    {
        std::cerr << "Could not decode image: " << stbi_failure_reason() << "\n";
        return nullptr;
    }
    auto texture = Create(pixels, width, height, srgb, pixelated, clampEdges);
    stbi_image_free(pixels);
    return texture;
}

std::shared_ptr<Texture> Texture::Create(const unsigned char* pixels, int width, int height,
                                         bool srgb, bool pixelated, bool clampEdges)
{
    std::shared_ptr<Texture> texture(new Texture());

    glGenTextures(1, &texture->m_Id);
    glBindTexture(GL_TEXTURE_2D, texture->m_Id);

    glTexImage2D(GL_TEXTURE_2D, 0, srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8,
                 width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glGenerateMipmap(GL_TEXTURE_2D);

    GLint wrap = clampEdges ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);

    // Pixel art keeps hard edges when you look closely; photos get smooth filtering
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    pixelated ? GL_NEAREST_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, pixelated ? GL_NEAREST : GL_LINEAR);

    // Anisotropic filtering keeps smooth textures sharp at shallow angles
    if (!pixelated)
    {
        while (glGetError() != GL_NO_ERROR) {}
        float maxAnisotropy = 0.0f;
        glGetFloatv(0x84FF, &maxAnisotropy); // GL_MAX_TEXTURE_MAX_ANISOTROPY
        if (glGetError() == GL_NO_ERROR && maxAnisotropy > 1.0f)
        {
            glTexParameterf(GL_TEXTURE_2D, 0x84FE, std::min(maxAnisotropy, 8.0f)); // GL_TEXTURE_MAX_ANISOTROPY
        }
    }

    return texture;
}

Texture::~Texture()
{
    if (m_Id) glDeleteTextures(1, &m_Id);
}

void Texture::Bind(unsigned int unit) const
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, m_Id);
}