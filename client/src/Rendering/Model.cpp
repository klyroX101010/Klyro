#include "Model.h"
#include "Shader.h"
#include "Texture.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <utility>
#include <vector>

using TextureCache = std::map<std::pair<const cgltf_image*, bool>, std::shared_ptr<Texture>>;

static std::string NodePath(const cgltf_node* node)
{
    std::string path;
    for (; node; node = node->parent)
    {
        std::string name = node->name ? node->name : "";
        for (char& c : name)
        {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        }
        path = name + "/" + path;
    }
    return path;
}

// Any direction at right angles to n (used when a model has no tangents)
static glm::vec3 AnyPerpendicular(const glm::vec3& n)
{
    glm::vec3 helper = std::abs(n.y) < 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    return glm::normalize(glm::cross(helper, n));
}

// Loads (or reuses) the image behind a glTF texture
static std::shared_ptr<Texture> LoadTexture(const cgltf_texture* texture, const std::string& baseDir,
                                            bool srgb, TextureCache& cache)
{
    if (!texture || !texture->image)
    {
        return nullptr;
    }

    const cgltf_image* image = texture->image;
    auto key = std::make_pair(image, srgb);
    auto found = cache.find(key);
    if (found != cache.end())
    {
        return found->second;
    }

    // The model's own sampler settings (9728 = NEAREST, 33071 = CLAMP_TO_EDGE)
    const cgltf_sampler* sampler = texture->sampler;
    const bool pixelated = sampler && sampler->mag_filter == 9728;
    const bool clampEdges = sampler && sampler->wrap_s == 33071 && sampler->wrap_t == 33071;

    std::shared_ptr<Texture> result;

    if (image->buffer_view)
    {
        // Image stored inside the .glb file
        const cgltf_buffer_view* view = image->buffer_view;
        const unsigned char* bytes = static_cast<const unsigned char*>(view->buffer->data) + view->offset;
        result = Texture::LoadFromMemory(bytes, view->size, srgb, pixelated, clampEdges);
    }
    else if (image->uri && std::strncmp(image->uri, "data:", 5) != 0)
    {
        // Image stored as a separate file next to the model
        std::vector<char> uri(image->uri, image->uri + std::strlen(image->uri) + 1);
        cgltf_decode_uri(uri.data());
        result = Texture::LoadFromFile(baseDir + uri.data(), srgb, pixelated, clampEdges);
    }
    else
    {
        std::cerr << "Unsupported image storage in model\n";
    }

    cache[key] = result;
    return result;
}

static Material BuildMaterial(const cgltf_material* source, const std::string& baseDir, TextureCache& cache)
{
    Material material;
    if (!source || !source->has_pbr_metallic_roughness)
    {
        return material;
    }

    const cgltf_pbr_metallic_roughness& pbr = source->pbr_metallic_roughness;

    // glTF colours are linear; our shader expects sRGB tints
    glm::vec3 color(pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2]);
    material.color = glm::pow(color, glm::vec3(1.0f / 2.2f));
    material.specStrength = glm::mix(0.05f, 0.8f, pbr.metallic_factor);
    material.shininess = glm::mix(96.0f, 8.0f, pbr.roughness_factor);

    material.baseColor = LoadTexture(pbr.base_color_texture.texture, baseDir, true, cache);
    material.metalRough = LoadTexture(pbr.metallic_roughness_texture.texture, baseDir, false, cache);
    material.normal = LoadTexture(source->normal_texture.texture, baseDir, false, cache);

    // Occlusion is only trusted when it lives in the same image as roughness (the common "ORM" layout)
    material.useOcclusion = source->occlusion_texture.texture != nullptr &&
                            source->occlusion_texture.texture == pbr.metallic_roughness_texture.texture;

    // "Mask" materials have see-through pixels (like the gun's texture)
    if (source->alpha_mode == cgltf_alpha_mode_mask)
    {
        material.alphaCutoff = std::max(source->alpha_cutoff, 0.01f);
    }

    return material;
}

std::unique_ptr<Model> Model::Load(const std::string& path, bool materialsOnly)
{
    cgltf_options options{};
    cgltf_data* data = nullptr;

    if (cgltf_parse_file(&options, path.c_str(), &data) != cgltf_result_success)
    {
        std::cerr << "Could not read model file: " << path << "\n";
        return nullptr;
    }
    if (cgltf_load_buffers(&options, data, path.c_str()) != cgltf_result_success)
    {
        std::cerr << "Could not load model data: " << path << "\n";
        cgltf_free(data);
        return nullptr;
    }

    std::string baseDir;
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos)
    {
        baseDir = path.substr(0, slash + 1);
    }

    TextureCache cache;
    auto model = std::make_unique<Model>();
    const float big = std::numeric_limits<float>::max();
    model->m_Min = glm::vec3(big);
    model->m_Max = glm::vec3(-big);

    bool done = false;

    for (cgltf_size n = 0; n < data->nodes_count && !done; ++n)
    {
        const cgltf_node& node = data->nodes[n];
        if (!node.mesh)
        {
            continue;
        }

        float matrixData[16];
        cgltf_node_transform_world(&node, matrixData);
        glm::mat4 world = glm::make_mat4(matrixData);
        glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(world)));

        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p)
        {
            const cgltf_primitive& prim = node.mesh->primitives[p];
            if (prim.type != cgltf_primitive_type_triangles)
            {
                continue;
            }

            // Materials-only mode: grab the first material and stop
            if (materialsOnly)
            {
                ModelPart part;
                part.material = BuildMaterial(prim.material, baseDir, cache);
                model->m_Parts.push_back(std::move(part));
                done = true;
                break;
            }

            const cgltf_accessor* posAccessor = nullptr;
            const cgltf_accessor* normalAccessor = nullptr;
            const cgltf_accessor* uvAccessor = nullptr;
            const cgltf_accessor* tangentAccessor = nullptr;
            for (cgltf_size a = 0; a < prim.attributes_count; ++a)
            {
                const cgltf_attribute& attr = prim.attributes[a];
                if (attr.index != 0) continue;
                if (attr.type == cgltf_attribute_type_position) posAccessor = attr.data;
                if (attr.type == cgltf_attribute_type_normal) normalAccessor = attr.data;
                if (attr.type == cgltf_attribute_type_texcoord) uvAccessor = attr.data;
                if (attr.type == cgltf_attribute_type_tangent) tangentAccessor = attr.data;
            }
            if (!posAccessor)
            {
                continue;
            }

            const size_t count = posAccessor->count;
            std::vector<glm::vec3> worldPositions(count);
            std::vector<glm::vec3> worldNormals(count, glm::vec3(0.0f, 1.0f, 0.0f));
            std::vector<glm::vec2> uvs(count, glm::vec2(0.0f));
            std::vector<glm::vec4> tangents(count, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));

            for (size_t i = 0; i < count; ++i)
            {
                glm::vec3 position;
                cgltf_accessor_read_float(posAccessor, i, glm::value_ptr(position), 3);
                worldPositions[i] = glm::vec3(world * glm::vec4(position, 1.0f));

                model->m_Min = glm::min(model->m_Min, worldPositions[i]);
                model->m_Max = glm::max(model->m_Max, worldPositions[i]);

                if (normalAccessor)
                {
                    glm::vec3 normal;
                    cgltf_accessor_read_float(normalAccessor, i, glm::value_ptr(normal), 3);
                    worldNormals[i] = glm::normalize(normalMatrix * normal);
                }

                if (uvAccessor)
                {
                    cgltf_accessor_read_float(uvAccessor, i, glm::value_ptr(uvs[i]), 2);
                }

                if (tangentAccessor)
                {
                    glm::vec4 local;
                    cgltf_accessor_read_float(tangentAccessor, i, glm::value_ptr(local), 4);
                    tangents[i] = glm::vec4(glm::normalize(glm::mat3(world) * glm::vec3(local)), local.w);
                }
                else
                {
                    tangents[i] = glm::vec4(AnyPerpendicular(worldNormals[i]), 1.0f);
                }
            }

            std::vector<unsigned int> indices;
            if (prim.indices)
            {
                for (cgltf_size i = 0; i < prim.indices->count; ++i)
                {
                    indices.push_back(static_cast<unsigned int>(cgltf_accessor_read_index(prim.indices, i)));
                }
            }
            else
            {
                for (size_t i = 0; i < count; ++i)
                {
                    indices.push_back(static_cast<unsigned int>(i));
                }
            }

            std::vector<Vertex> vertices;
            std::vector<unsigned int> finalIndices;

            if (normalAccessor)
            {
                for (size_t i = 0; i < count; ++i)
                {
                    vertices.push_back({ worldPositions[i], worldNormals[i], uvs[i], tangents[i] });
                }
                finalIndices = indices;
            }
            else
            {
                // No normals in the file: make flat ones, one per triangle
                for (size_t i = 0; i + 2 < indices.size(); i += 3)
                {
                    unsigned int ia = indices[i], ib = indices[i + 1], ic = indices[i + 2];
                    if (ia >= count || ib >= count || ic >= count) continue;

                    glm::vec3 a = worldPositions[ia];
                    glm::vec3 b = worldPositions[ib];
                    glm::vec3 c = worldPositions[ic];
                    glm::vec3 cross = glm::cross(b - a, c - a);
                    glm::vec3 faceNormal = glm::length(cross) > 1e-8f ? glm::normalize(cross)
                                                                      : glm::vec3(0.0f, 1.0f, 0.0f);
                    glm::vec4 faceTangent(AnyPerpendicular(faceNormal), 1.0f);

                    unsigned int start = static_cast<unsigned int>(vertices.size());
                    vertices.push_back({ a, faceNormal, uvs[ia], faceTangent });
                    vertices.push_back({ b, faceNormal, uvs[ib], faceTangent });
                    vertices.push_back({ c, faceNormal, uvs[ic], faceTangent });
                    finalIndices.push_back(start);
                    finalIndices.push_back(start + 1);
                    finalIndices.push_back(start + 2);
                }
            }

            if (vertices.empty() || finalIndices.empty())
            {
                continue;
            }

            ModelPart part;
            part.material = BuildMaterial(prim.material, baseDir, cache);
            part.path = NodePath(&node);
            part.mesh = std::make_unique<Mesh>(vertices, finalIndices);
            model->m_Parts.push_back(std::move(part));
        }
    }

    cgltf_free(data);

    if (model->m_Parts.empty())
    {
        std::cerr << "Model has no triangle meshes: " << path << "\n";
        return nullptr;
    }

    std::cout << "Loaded model: " << path << " (" << model->m_Parts.size() << " parts)\n";
    return model;
}

void Model::Draw(const Shader& shader, const glm::mat4& transform) const
{
    Draw(shader, transform, std::vector<NodeTransform>{});
}

void Model::Draw(const Shader& shader, const glm::mat4& transform,
                 const std::vector<NodeTransform>& nodeTransforms) const
{
    for (const ModelPart& part : m_Parts)
    {
        if (!part.mesh)
        {
            continue;
        }

        // Pieces named in nodeTransforms get moved; everything else stays put
        glm::mat4 matrix = transform;
        for (const NodeTransform& nodeTransform : nodeTransforms)
        {
            if (part.path.find(nodeTransform.name) != std::string::npos)
            {
                matrix = matrix * nodeTransform.matrix;
            }
        }

        shader.SetMat4("model", matrix);
        part.material.Apply(shader);
        part.mesh->Draw();
    }
}

void Model::DrawDepth(const Shader& shader, const glm::mat4& transform) const
{
    shader.SetMat4("model", transform);

    for (const ModelPart& part : m_Parts)
    {
        if (part.mesh)
        {
            part.mesh->Draw();
        }
    }
}