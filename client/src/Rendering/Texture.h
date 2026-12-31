#pragma once

#include <cstddef>
#include <memory>
#include <string>

class Texture
{
public:
    // true for colour images, false for data images (normal / roughness maps)
    // crisp blocky pixels when magnified (pixel-art and Minecraft-style models)
    // don't repeat the image outside the 0..1 range
    static std::shared_ptr<Texture> LoadFromFile(const std::string& path, bool srgb,
                                                 bool pixelated = false, bool clampEdges = false);
    static std::shared_ptr<Texture> LoadFromMemory(const unsigned char* data, size_t size, bool srgb,
                                                   bool pixelated = false, bool clampEdges = false);

    ~Texture();
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    void Bind(unsigned int unit) const;

private:
    Texture() = default;
    static std::shared_ptr<Texture> Create(const unsigned char* pixels, int width, int height,
                                           bool srgb, bool pixelated, bool clampEdges);

    unsigned int m_Id = 0;
};