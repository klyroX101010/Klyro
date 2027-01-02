#include "StudioGeometry.h"

#ifndef KLYRO_STUDIO_GEOMETRY_NO_GLTF_IMPORT
#include <cgltf.h>
#endif
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <glm/gtc/type_ptr.hpp>
#include <limits>
#include <memory>
#include <openssl/evp.h>
#include <string_view>
#include <utility>

namespace
{
constexpr std::size_t MaxImportFileBytes = 8 * 1024 * 1024;
constexpr std::size_t MaxMeshVertices = 100000;
constexpr std::size_t MaxMeshIndices = 300000;
constexpr std::size_t MaxRawMeshBytes =
    MaxMeshVertices * sizeof(float) * 8 + MaxMeshIndices * sizeof(std::uint32_t);
constexpr std::size_t MaxCompressedMeshBytes = 5 * 1024 * 1024;
constexpr float MaxMeshExtent = 1000.0f;
constexpr float TerrainMinHeight = -16.0f;
constexpr float TerrainMaxHeight = 16.0f;
constexpr float TerrainHalfSize = 16.0f;
const std::array<glm::vec3, 5> TerrainPalette = {{
    {0.30f, 0.62f, 0.28f},
    {0.48f, 0.32f, 0.19f},
    {0.82f, 0.72f, 0.45f},
    {0.44f, 0.47f, 0.50f},
    {0.12f, 0.48f, 0.78f},
}};

bool ReadBoundedFile(const std::filesystem::path& path, std::string& contents,
                     std::string& error)
{
    std::error_code fileError;
    const std::uintmax_t size = std::filesystem::file_size(path, fileError);
    if (fileError)
    {
        error = "Could not read the file: " + fileError.message();
        return false;
    }
    if (size == 0 || size > MaxImportFileBytes)
    {
        error = "Import file must be between 1 byte and 8 MiB";
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        error = "Could not open the import file";
        return false;
    }
    contents.resize(static_cast<std::size_t>(size));
    file.read(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!file || file.peek() != std::char_traits<char>::eof())
    {
        contents.clear();
        error = "Import file changed or could not be read completely";
        return false;
    }
    return true;
}

bool ValidName(const std::string& name)
{
    if (name.empty() || name.size() > 48)
        return false;
    for (unsigned char c : name)
        if (c < 0x20 || c == 0x7f)
            return false;
    return true;
}

bool ValidAssetId(const std::string& assetId)
{
    if (assetId.empty())
        return true;
    if (assetId.size() > 128)
        return false;
    return std::all_of(assetId.begin(), assetId.end(), [](unsigned char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_' ||
               c == ':' || c == '.';
    });
}

std::string Sha256(const unsigned char* data, std::size_t size)
{
    unsigned char digest[EVP_MAX_MD_SIZE]{};
    unsigned int length = 0;
    if (EVP_Digest(data, size, digest, &length, EVP_sha256(), nullptr) != 1 ||
        length != 32)
        return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (unsigned int i = 0; i < length; ++i)
    {
        result.push_back(hex[digest[i] >> 4]);
        result.push_back(hex[digest[i] & 15]);
    }
    return result;
}

std::string EncodeBase64(const std::vector<unsigned char>& input)
{
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    result.reserve((input.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < input.size(); i += 3)
    {
        const unsigned int a = input[i];
        const unsigned int b = i + 1 < input.size() ? input[i + 1] : 0;
        const unsigned int c = i + 2 < input.size() ? input[i + 2] : 0;
        const unsigned int value = (a << 16) | (b << 8) | c;
        result.push_back(alphabet[(value >> 18) & 63]);
        result.push_back(alphabet[(value >> 12) & 63]);
        result.push_back(i + 1 < input.size() ? alphabet[(value >> 6) & 63] : '=');
        result.push_back(i + 2 < input.size() ? alphabet[value & 63] : '=');
    }
    return result;
}

int Base64Value(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool DecodeBase64(const std::string& input, std::vector<unsigned char>& output)
{
    if (input.empty() || input.size() % 4 != 0 ||
        input.size() > ((MaxCompressedMeshBytes + 2) / 3) * 4)
        return false;
    output.clear();
    output.reserve(input.size() / 4 * 3);
    for (std::size_t i = 0; i < input.size(); i += 4)
    {
        const bool pad2 = input[i + 2] == '=';
        const bool pad3 = input[i + 3] == '=';
        if ((pad2 && !pad3) ||
            (i + 4 != input.size() && (pad2 || pad3)))
            return false;
        const int a = Base64Value(static_cast<unsigned char>(input[i]));
        const int b = Base64Value(static_cast<unsigned char>(input[i + 1]));
        const int c = pad2 ? 0 : Base64Value(static_cast<unsigned char>(input[i + 2]));
        const int d = pad3 ? 0 : Base64Value(static_cast<unsigned char>(input[i + 3]));
        if (a < 0 || b < 0 || c < 0 || d < 0)
            return false;
        const unsigned int value = (static_cast<unsigned int>(a) << 18) |
                                   (static_cast<unsigned int>(b) << 12) |
                                   (static_cast<unsigned int>(c) << 6) |
                                   static_cast<unsigned int>(d);
        output.push_back(static_cast<unsigned char>((value >> 16) & 0xff));
        if (!pad2)
            output.push_back(static_cast<unsigned char>((value >> 8) & 0xff));
        if (!pad3)
            output.push_back(static_cast<unsigned char>(value & 0xff));
    }
    return output.size() <= MaxCompressedMeshBytes;
}

void AppendU32(std::vector<unsigned char>& bytes, std::uint32_t value)
{
    for (unsigned int shift = 0; shift < 32; shift += 8)
        bytes.push_back(static_cast<unsigned char>((value >> shift) & 0xff));
}

bool ReadU32(const std::vector<unsigned char>& bytes, std::size_t& offset,
             std::uint32_t& value)
{
    if (offset > bytes.size() || bytes.size() - offset < 4)
        return false;
    value = static_cast<std::uint32_t>(bytes[offset]) |
            (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
            (static_cast<std::uint32_t>(bytes[offset + 2]) << 16) |
            (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
    offset += 4;
    return true;
}

void AppendFloat(std::vector<unsigned char>& bytes, float value)
{
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    AppendU32(bytes, bits);
}

bool ReadFloat(const std::vector<unsigned char>& bytes, std::size_t& offset,
               float& value)
{
    std::uint32_t bits = 0;
    if (!ReadU32(bytes, offset, bits))
        return false;
    std::memcpy(&value, &bits, sizeof(value));
    return std::isfinite(value);
}

bool GeometryWithinLimits(const std::vector<StudioMeshVertex>& vertices,
                          const std::vector<std::uint32_t>& indices,
                          std::string& error)
{
    if (vertices.empty() || vertices.size() > MaxMeshVertices ||
        indices.empty() || indices.size() > MaxMeshIndices ||
        indices.size() % 3 != 0)
    {
        error = "Mesh must contain at most 100,000 vertices and 100,000 triangles";
        return false;
    }
    for (const StudioMeshVertex& vertex : vertices)
    {
        if (!std::isfinite(vertex.position.x) || !std::isfinite(vertex.position.y) ||
            !std::isfinite(vertex.position.z) || !std::isfinite(vertex.normal.x) ||
            !std::isfinite(vertex.normal.y) || !std::isfinite(vertex.normal.z) ||
            !std::isfinite(vertex.uv.x) || !std::isfinite(vertex.uv.y))
        {
            error = "Mesh contains a non-finite vertex value";
            return false;
        }
        if (std::abs(vertex.position.x) > 1000000.0f ||
            std::abs(vertex.position.y) > 1000000.0f ||
            std::abs(vertex.position.z) > 1000000.0f)
        {
            error = "Mesh vertex position exceeds the supported coordinate range";
            return false;
        }
    }
    for (std::uint32_t index : indices)
    {
        if (index >= vertices.size())
        {
            error = "Mesh contains an out-of-range index";
            return false;
        }
    }
    return true;
}

bool NormalizeGeometry(std::vector<StudioMeshVertex>& vertices,
                       std::vector<std::uint32_t>& indices,
                       glm::vec3& dimensions, std::string& error)
{
    if (!GeometryWithinLimits(vertices, indices, error))
        return false;
    glm::vec3 minimum(std::numeric_limits<float>::max());
    glm::vec3 maximum(std::numeric_limits<float>::lowest());
    for (const StudioMeshVertex& vertex : vertices)
    {
        minimum = glm::min(minimum, vertex.position);
        maximum = glm::max(maximum, vertex.position);
    }
    dimensions = maximum - minimum;
    if (!std::isfinite(dimensions.x) || !std::isfinite(dimensions.y) ||
        !std::isfinite(dimensions.z) || dimensions.x > MaxMeshExtent ||
        dimensions.y > MaxMeshExtent || dimensions.z > MaxMeshExtent)
    {
        error = "Mesh extent exceeds the 1,000-unit limit";
        return false;
    }
    for (int axis = 0; axis < 3; ++axis)
    {
        if (dimensions[axis] < 0.0001f)
            dimensions[axis] = 1.0f;
    }
    const glm::vec3 center = minimum + dimensions * 0.5f;
    for (StudioMeshVertex& vertex : vertices)
    {
        vertex.position = (vertex.position - center) / dimensions;
        if (glm::length(vertex.normal) < 1e-8f)
            vertex.normal = {0.0f, 1.0f, 0.0f};
        else
            vertex.normal = glm::normalize(vertex.normal);
    }
    return true;
}

#ifndef KLYRO_STUDIO_GEOMETRY_NO_GLTF_IMPORT
void GenerateNormals(std::vector<StudioMeshVertex>& vertices,
                     const std::vector<std::uint32_t>& indices)
{
    for (StudioMeshVertex& vertex : vertices)
        vertex.normal = glm::vec3(0.0f);
    for (std::size_t i = 0; i < indices.size(); i += 3)
    {
        StudioMeshVertex& a = vertices[indices[i]];
        StudioMeshVertex& b = vertices[indices[i + 1]];
        StudioMeshVertex& c = vertices[indices[i + 2]];
        const glm::vec3 normal = glm::cross(b.position - a.position,
                                            c.position - a.position);
        a.normal += normal;
        b.normal += normal;
        c.normal += normal;
    }
    for (StudioMeshVertex& vertex : vertices)
    {
        if (glm::length(vertex.normal) < 1e-8f)
            vertex.normal = {0.0f, 1.0f, 0.0f};
        else
            vertex.normal = glm::normalize(vertex.normal);
    }
}
#endif

#ifndef KLYRO_STUDIO_GEOMETRY_NO_GLTF_IMPORT
bool ParseNumericArray(std::string_view contents, std::size_t begin,
                       std::vector<double>& values, std::size_t maximum)
{
    const std::size_t open = contents.find('{', begin);
    const std::size_t array = contents.find("a:", open);
    const std::size_t close = contents.find('}', array);
    if (open == std::string_view::npos || array == std::string_view::npos ||
        close == std::string_view::npos)
        return false;
    const char* cursor = contents.data() + array + 2;
    const char* end = contents.data() + close;
    values.clear();
    while (cursor < end)
    {
        while (cursor < end &&
               (*cursor == ',' || *cursor == ' ' || *cursor == '\t' ||
                *cursor == '\r' || *cursor == '\n'))
            ++cursor;
        if (cursor == end)
            break;
        char* parsedEnd = nullptr;
        const double value = std::strtod(cursor, &parsedEnd);
        if (parsedEnd == cursor || parsedEnd > end || !std::isfinite(value) ||
            values.size() >= maximum)
            return false;
        values.push_back(value);
        cursor = parsedEnd;
    }
    return !values.empty();
}

bool ImportAsciiFbx(const std::string& contents,
                    std::vector<StudioMeshVertex>& vertices,
                    std::vector<std::uint32_t>& indices, std::string& error)
{
    if (contents.rfind("Kaydara FBX Binary", 0) == 0)
    {
        error = "Binary FBX is not supported; export the FBX as ASCII or glTF";
        return false;
    }
    const std::size_t verticesField = contents.find("Vertices:");
    const std::size_t indicesField = contents.find("PolygonVertexIndex:");
    std::vector<double> rawVertices;
    std::vector<double> rawIndices;
    if (verticesField == std::string::npos ||
        indicesField == std::string::npos ||
        !ParseNumericArray(contents, verticesField, rawVertices,
                           MaxMeshVertices * 3) ||
        !ParseNumericArray(contents, indicesField, rawIndices,
                           MaxMeshIndices))
    {
        error = "ASCII FBX must contain bounded Vertices and PolygonVertexIndex arrays";
        return false;
    }
    if (rawVertices.size() % 3 != 0 ||
        rawVertices.size() / 3 > MaxMeshVertices)
    {
        error = "FBX vertex array has an invalid size";
        return false;
    }
    vertices.reserve(rawVertices.size() / 3);
    for (std::size_t i = 0; i < rawVertices.size(); i += 3)
    {
        StudioMeshVertex vertex;
        vertex.position = {static_cast<float>(rawVertices[i]),
                           static_cast<float>(rawVertices[i + 1]),
                           static_cast<float>(rawVertices[i + 2])};
        if (!std::isfinite(vertex.position.x) ||
            !std::isfinite(vertex.position.y) ||
            !std::isfinite(vertex.position.z))
        {
            error = "FBX contains an out-of-range vertex";
            return false;
        }
        vertices.push_back(vertex);
    }
    std::vector<std::uint32_t> polygon;
    for (double encoded : rawIndices)
    {
        if (std::floor(encoded) != encoded ||
            encoded < -static_cast<double>(vertices.size()) ||
            encoded >= static_cast<double>(vertices.size()))
        {
            error = "FBX contains an invalid polygon index";
            return false;
        }
        const bool endPolygon = encoded < 0;
        const std::uint32_t index = static_cast<std::uint32_t>(
            endPolygon ? -encoded - 1.0 : encoded);
        polygon.push_back(index);
        if (endPolygon)
        {
            if (polygon.size() < 3)
            {
                error = "FBX polygon has fewer than three vertices";
                return false;
            }
            for (std::size_t i = 1; i + 1 < polygon.size(); ++i)
                indices.insert(indices.end(), {polygon[0], polygon[i], polygon[i + 1]});
            polygon.clear();
        }
    }
    if (!polygon.empty())
    {
        error = "FBX polygon index list is not terminated";
        return false;
    }
    if (!GeometryWithinLimits(vertices, indices, error))
        return false;
    GenerateNormals(vertices, indices);
    return true;
}

bool ImportGltf(const std::filesystem::path& path, const std::string& contents,
                std::vector<StudioMeshVertex>& vertices,
                std::vector<std::uint32_t>& indices, std::string& error)
{
    cgltf_options options{};
    cgltf_data* rawData = nullptr;
    const cgltf_result parsed = cgltf_parse(
        &options, contents.data(), contents.size(), &rawData);
    if (parsed != cgltf_result_success || !rawData)
    {
        error = "The glTF document is invalid";
        if (rawData)
            cgltf_free(rawData);
        return false;
    }
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(rawData, cgltf_free);
    if (data->buffers_count > 16 || data->nodes_count > 4096 ||
        data->meshes_count > 256 || data->accessors_count > 4096)
    {
        error = "glTF structure exceeds the supported object limits";
        return false;
    }
    for (cgltf_size i = 0; i < data->buffers_count; ++i)
    {
        const char* uri = data->buffers[i].uri;
        if (uri && std::strncmp(uri, "data:", 5) != 0)
        {
            error = "glTF imports must embed their buffers; external files are not loaded";
            return false;
        }
        if (data->buffers[i].size > MaxImportFileBytes)
        {
            error = "glTF buffer exceeds the 8 MiB import limit";
            return false;
        }
    }
    if (cgltf_load_buffers(&options, data.get(), path.string().c_str()) !=
            cgltf_result_success ||
        cgltf_validate(data.get()) != cgltf_result_success)
    {
        error = "glTF buffers are missing or structurally invalid";
        return false;
    }

    for (cgltf_size n = 0; n < data->nodes_count; ++n)
    {
        const cgltf_node& node = data->nodes[n];
        if (!node.mesh)
            continue;
        float matrixValues[16];
        cgltf_node_transform_world(&node, matrixValues);
        const glm::mat4 transform = glm::make_mat4(matrixValues);
        const glm::mat3 normalTransform =
            glm::transpose(glm::inverse(glm::mat3(transform)));
        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p)
        {
            const cgltf_primitive& primitive = node.mesh->primitives[p];
            if (primitive.type != cgltf_primitive_type_triangles)
                continue;
            const cgltf_accessor* positions = nullptr;
            const cgltf_accessor* normals = nullptr;
            const cgltf_accessor* uvs = nullptr;
            for (cgltf_size a = 0; a < primitive.attributes_count; ++a)
            {
                const cgltf_attribute& attribute = primitive.attributes[a];
                if (attribute.index != 0)
                    continue;
                if (attribute.type == cgltf_attribute_type_position)
                    positions = attribute.data;
                else if (attribute.type == cgltf_attribute_type_normal)
                    normals = attribute.data;
                else if (attribute.type == cgltf_attribute_type_texcoord)
                    uvs = attribute.data;
            }
            if (!positions || positions->count == 0 ||
                positions->count > MaxMeshVertices ||
                vertices.size() + positions->count > MaxMeshVertices)
            {
                error = "glTF primitive has no positions or exceeds the vertex limit";
                return false;
            }
            if ((normals && normals->count != positions->count) ||
                (uvs && uvs->count != positions->count))
            {
                error = "glTF vertex attributes have inconsistent counts";
                return false;
            }
            const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
            for (cgltf_size i = 0; i < positions->count; ++i)
            {
                float positionValues[3];
                if (!cgltf_accessor_read_float(positions, i, positionValues, 3))
                {
                    error = "glTF position accessor is invalid";
                    return false;
                }
                StudioMeshVertex vertex;
                vertex.position = glm::vec3(transform *
                    glm::vec4(positionValues[0], positionValues[1], positionValues[2], 1.0f));
                if (normals)
                {
                    float normalValues[3];
                    if (!cgltf_accessor_read_float(normals, i, normalValues, 3))
                    {
                        error = "glTF normal accessor is invalid";
                        return false;
                    }
                    vertex.normal = normalTransform *
                        glm::vec3(normalValues[0], normalValues[1], normalValues[2]);
                }
                if (uvs)
                {
                    float uvValues[2];
                    if (!cgltf_accessor_read_float(uvs, i, uvValues, 2))
                    {
                        error = "glTF texture coordinates are invalid";
                        return false;
                    }
                    vertex.uv = {uvValues[0], uvValues[1]};
                }
                if (!std::isfinite(vertex.position.x) ||
                    !std::isfinite(vertex.position.y) ||
                    !std::isfinite(vertex.position.z) ||
                    !std::isfinite(vertex.normal.x) ||
                    !std::isfinite(vertex.normal.y) ||
                    !std::isfinite(vertex.normal.z))
                {
                    error = "glTF contains a non-finite vertex";
                    return false;
                }
                vertices.push_back(vertex);
            }
            const std::size_t primitiveStart = indices.size();
            if (primitive.indices)
            {
                if (primitive.indices->count % 3 != 0 ||
                    indices.size() + primitive.indices->count > MaxMeshIndices)
                {
                    error = "glTF index list is not triangles or exceeds the index limit";
                    return false;
                }
                for (cgltf_size i = 0; i < primitive.indices->count; ++i)
                {
                    const cgltf_size index =
                        cgltf_accessor_read_index(primitive.indices, i);
                    if (index >= positions->count)
                    {
                        error = "glTF index is outside the vertex range";
                        return false;
                    }
                    indices.push_back(base + static_cast<std::uint32_t>(index));
                }
            }
            else
            {
                if (positions->count % 3 != 0 ||
                    indices.size() + positions->count > MaxMeshIndices)
                {
                    error = "Unindexed glTF primitive is not a triangle list";
                    return false;
                }
                for (cgltf_size i = 0; i < positions->count; ++i)
                    indices.push_back(base + static_cast<std::uint32_t>(i));
            }
            if (!normals)
            {
                std::vector<std::uint32_t> localIndices(
                    indices.begin() + static_cast<std::ptrdiff_t>(primitiveStart),
                    indices.end());
                std::vector<StudioMeshVertex> localVertices(
                    vertices.begin() + base, vertices.end());
                GenerateNormals(localVertices, localIndices);
                std::copy(localVertices.begin(), localVertices.end(),
                          vertices.begin() + base);
            }
        }
    }
    if (!GeometryWithinLimits(vertices, indices, error))
        return false;
    if (std::all_of(vertices.begin(), vertices.end(), [](const StudioMeshVertex& vertex)
        { return glm::length(vertex.normal) < 1e-8f; }))
        GenerateNormals(vertices, indices);
    return true;
}
#endif

bool ParsePgmToken(const std::string& contents, std::size_t& offset,
                   std::string& token)
{
    token.clear();
    while (offset < contents.size())
    {
        const unsigned char c = static_cast<unsigned char>(contents[offset]);
        if (c == '#')
        {
            while (offset < contents.size() && contents[offset] != '\n')
                ++offset;
        }
        else if (c <= 0x20)
            ++offset;
        else
            break;
    }
    const std::size_t start = offset;
    while (offset < contents.size())
    {
        const unsigned char c = static_cast<unsigned char>(contents[offset]);
        if (c <= 0x20 || c == '#')
            break;
        ++offset;
    }
    if (offset == start)
        return false;
    token = contents.substr(start, offset - start);
    return true;
}

bool ParsePositiveInt(const std::string& text, int& value)
{
    if (text.empty())
        return false;
    long long parsed = 0;
    for (unsigned char c : text)
    {
        if (c < '0' || c > '9')
            return false;
        parsed = parsed * 10 + c - '0';
        if (parsed > 65535)
            return false;
    }
    if (parsed <= 0)
        return false;
    value = static_cast<int>(parsed);
    return true;
}

} // namespace

bool ValidateStudioTerrain(const StudioTerrain& terrain, std::string& error)
{
    if (!std::isfinite(terrain.waterLevel) ||
        terrain.waterLevel < TerrainMinHeight || terrain.waterLevel > TerrainMaxHeight)
    {
        error = "Terrain water level is outside the supported range";
        return false;
    }
    for (float height : terrain.heights)
    {
        if (!std::isfinite(height) ||
            height < TerrainMinHeight || height > TerrainMaxHeight)
        {
            error = "Terrain height samples must be finite and between -16 and 16";
            return false;
        }
    }
    for (std::uint8_t paint : terrain.paint)
    {
        if (paint >= TerrainPalette.size())
        {
            error = "Terrain paint contains an unsupported material";
            return false;
        }
    }
    return true;
}

bool ValidateStudioMeshAsset(const StudioMeshAsset& asset, std::string& error)
{
    if (asset.assetType != "mesh" || !ValidAssetId(asset.assetId) ||
        !ValidName(asset.name) ||
        (asset.sourceFormat != "glTF" && asset.sourceFormat != "FBX" &&
         asset.sourceFormat != "CSG") ||
        asset.mimeType != "application/vnd.klyro.mesh" ||
        asset.payloadEncoding != "zlib+base64" ||
        asset.vertexCount == 0 || asset.vertexCount > MaxMeshVertices ||
        asset.indexCount == 0 || asset.indexCount > MaxMeshIndices ||
        asset.indexCount % 3 != 0 || asset.payload.empty() ||
        asset.payload.size() > ((MaxCompressedMeshBytes + 2) / 3) * 4 ||
        asset.sha256.size() != 64)
    {
        error = "Mesh asset metadata is invalid or exceeds import limits";
        return false;
    }
    if (!std::all_of(asset.sha256.begin(), asset.sha256.end(),
                     [](unsigned char c)
                     { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
    {
        error = "Mesh asset SHA-256 metadata is invalid";
        return false;
    }
    std::vector<unsigned char> compressed;
    if (!DecodeBase64(asset.payload, compressed))
    {
        error = "Mesh asset data is not valid bounded base64";
        return false;
    }
    if (asset.sizeBytes != compressed.size())
    {
        error = "Mesh payload size does not match its encoded byte count";
        return false;
    }
    const std::size_t expected =
        static_cast<std::size_t>(asset.vertexCount) * sizeof(float) * 8 +
        static_cast<std::size_t>(asset.indexCount) * sizeof(std::uint32_t);
    if (expected > MaxRawMeshBytes)
    {
        error = "Mesh asset decompressed size exceeds the limit";
        return false;
    }
    if (asset.uncompressedSizeBytes != expected)
    {
        error = "Mesh decompressed size does not match its vertex and index counts";
        return false;
    }
    std::vector<unsigned char> raw(expected);
    uLongf rawLength = static_cast<uLongf>(raw.size());
    const int result = uncompress(raw.data(), &rawLength,
                                  compressed.data(),
                                  static_cast<uLong>(compressed.size()));
    if (result != Z_OK || rawLength != expected)
    {
        error = "Mesh asset compressed payload is invalid";
        return false;
    }
    if (Sha256(compressed.data(), compressed.size()) != asset.sha256)
    {
        error = "Mesh asset SHA-256 checksum does not match its payload";
        return false;
    }
    std::size_t offset = 0;
    for (std::uint32_t i = 0; i < asset.vertexCount; ++i)
    {
        float values[8]{};
        for (float& value : values)
            if (!ReadFloat(raw, offset, value))
            {
                error = "Mesh asset contains invalid vertex values";
                return false;
            }
        if (std::abs(values[0]) > 0.5001f ||
            std::abs(values[1]) > 0.5001f ||
            std::abs(values[2]) > 0.5001f ||
            std::abs(values[3]) > 1.01f ||
            std::abs(values[4]) > 1.01f ||
            std::abs(values[5]) > 1.01f ||
            std::abs(values[6]) > 10000.0f ||
            std::abs(values[7]) > 10000.0f)
        {
            error = "Mesh vertex is outside normalized geometry limits";
            return false;
        }
    }
    for (std::uint32_t i = 0; i < asset.indexCount; ++i)
    {
        std::uint32_t index = 0;
        if (!ReadU32(raw, offset, index) || index >= asset.vertexCount)
        {
            error = "Mesh asset contains an out-of-range index";
            return false;
        }
    }
    return true;
}

bool EncodeStudioMesh(const std::string& name, const std::string& format,
                      const std::vector<StudioMeshVertex>& vertices,
                      const std::vector<std::uint32_t>& indices,
                      StudioMeshAsset& asset, std::string& error)
{
    if (!ValidName(name) ||
        (format != "glTF" && format != "FBX" && format != "CSG") ||
        !GeometryWithinLimits(vertices, indices, error))
    {
        if (error.empty())
            error = "Mesh name or format is invalid";
        return false;
    }
    std::vector<unsigned char> raw;
    raw.reserve(vertices.size() * sizeof(float) * 8 +
                indices.size() * sizeof(std::uint32_t));
    for (const StudioMeshVertex& vertex : vertices)
    {
        AppendFloat(raw, vertex.position.x);
        AppendFloat(raw, vertex.position.y);
        AppendFloat(raw, vertex.position.z);
        AppendFloat(raw, vertex.normal.x);
        AppendFloat(raw, vertex.normal.y);
        AppendFloat(raw, vertex.normal.z);
        AppendFloat(raw, vertex.uv.x);
        AppendFloat(raw, vertex.uv.y);
    }
    for (std::uint32_t index : indices)
        AppendU32(raw, index);
    if (raw.size() > MaxRawMeshBytes)
    {
        error = "Mesh raw data exceeds the supported size";
        return false;
    }
    uLongf compressedLength = compressBound(static_cast<uLong>(raw.size()));
    if (compressedLength > MaxCompressedMeshBytes)
    {
        error = "Compressed mesh would exceed the 5 MiB asset limit";
        return false;
    }
    std::vector<unsigned char> compressed(static_cast<std::size_t>(compressedLength));
    const int compressedResult = compress2(
        compressed.data(), &compressedLength, raw.data(),
        static_cast<uLong>(raw.size()), Z_BEST_COMPRESSION);
    if (compressedResult != Z_OK || compressedLength > MaxCompressedMeshBytes)
    {
        error = "Could not compress the imported mesh";
        return false;
    }
    compressed.resize(static_cast<std::size_t>(compressedLength));
    StudioMeshAsset encoded;
    encoded.assetId = "local-sha256-" + Sha256(compressed.data(), compressed.size());
    encoded.name = name;
    encoded.sourceFormat = format;
    encoded.sizeBytes = static_cast<std::uint32_t>(compressedLength);
    encoded.uncompressedSizeBytes = static_cast<std::uint32_t>(raw.size());
    encoded.sha256 = Sha256(compressed.data(), compressed.size());
    if (encoded.sha256.empty())
    {
        error = "Could not calculate the mesh SHA-256 checksum";
        return false;
    }
    encoded.vertexCount = static_cast<std::uint32_t>(vertices.size());
    encoded.indexCount = static_cast<std::uint32_t>(indices.size());
    encoded.payload = EncodeBase64(compressed);
    asset = std::move(encoded);
    return true;
}

bool DecodeStudioMesh(const StudioMeshAsset& asset,
                      std::vector<StudioMeshVertex>& vertices,
                      std::vector<std::uint32_t>& indices, std::string& error)
{
    if (!ValidateStudioMeshAsset(asset, error))
        return false;
    std::vector<unsigned char> compressed;
    if (!DecodeBase64(asset.payload, compressed))
    {
        error = "Mesh asset data is invalid";
        return false;
    }
    const std::size_t vertexCount = asset.vertexCount;
    const std::size_t indexCount = asset.indexCount;
    const std::size_t rawSize = vertexCount * sizeof(float) * 8 +
                                indexCount * sizeof(std::uint32_t);
    std::vector<unsigned char> raw(rawSize);
    uLongf rawLength = static_cast<uLongf>(raw.size());
    if (uncompress(raw.data(), &rawLength, compressed.data(),
                   static_cast<uLong>(compressed.size())) != Z_OK ||
        rawLength != rawSize)
    {
        error = "Mesh asset compressed payload is invalid";
        return false;
    }
    std::vector<StudioMeshVertex> decodedVertices(vertexCount);
    std::vector<std::uint32_t> decodedIndices(indexCount);
    std::size_t offset = 0;
    for (StudioMeshVertex& vertex : decodedVertices)
    {
        if (!ReadFloat(raw, offset, vertex.position.x) ||
            !ReadFloat(raw, offset, vertex.position.y) ||
            !ReadFloat(raw, offset, vertex.position.z) ||
            !ReadFloat(raw, offset, vertex.normal.x) ||
            !ReadFloat(raw, offset, vertex.normal.y) ||
            !ReadFloat(raw, offset, vertex.normal.z) ||
            !ReadFloat(raw, offset, vertex.uv.x) ||
            !ReadFloat(raw, offset, vertex.uv.y))
        {
            error = "Mesh asset contains invalid numeric data";
            return false;
        }
    }
    for (std::uint32_t& index : decodedIndices)
        if (!ReadU32(raw, offset, index))
        {
            error = "Mesh asset index data is truncated";
            return false;
        }
    if (!GeometryWithinLimits(decodedVertices, decodedIndices, error))
        return false;
    vertices = std::move(decodedVertices);
    indices = std::move(decodedIndices);
    return true;
}

#ifndef KLYRO_STUDIO_GEOMETRY_NO_GLTF_IMPORT
bool ImportStudioMeshFile(const std::filesystem::path& path,
                          const std::string& name, StudioMeshAsset& asset,
                          StudioPart& part, std::string& error)
{
    if (!ValidName(name))
    {
        error = "Imported mesh name must be between 1 and 48 characters";
        return false;
    }
    std::string contents;
    if (!ReadBoundedFile(path, contents, error))
        return false;
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::vector<StudioMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::string format;
    if (extension == ".gltf" || extension == ".glb")
    {
        if (!ImportGltf(path, contents, vertices, indices, error))
            return false;
        format = "glTF";
    }
    else if (extension == ".fbx")
    {
        if (!ImportAsciiFbx(contents, vertices, indices, error))
            return false;
        format = "FBX";
    }
    else
    {
        error = "Supported mesh formats are .gltf, .glb, and ASCII .fbx";
        return false;
    }
    glm::vec3 dimensions;
    if (!NormalizeGeometry(vertices, indices, dimensions, error))
        return false;
    StudioMeshAsset encoded;
    if (!EncodeStudioMesh(name, format, vertices, indices, encoded, error))
        return false;
    StudioPart imported;
    imported.name = name;
    imported.meshName = name;
    imported.size = glm::max(dimensions, glm::vec3(0.05f));
    imported.position = {0.0f, imported.size.y * 0.5f, 0.0f};
    imported.color = {0.78f, 0.78f, 0.82f};
    asset = std::move(encoded);
    part = std::move(imported);
    return true;
}
#endif

bool CreateStudioSolidResult(StudioSolidOperation operation,
                             const StudioPart& first, const StudioPart& second,
                             const std::string& name, StudioMeshAsset& asset,
                             StudioPart& part, std::string& error)
{
    if (!ValidName(name) || !first.meshName.empty() || !second.meshName.empty() ||
        glm::length(first.rotation) > 0.001f ||
        glm::length(second.rotation) > 0.001f)
    {
        error = "Solid modeling requires two unrotated box parts and a valid result name";
        return false;
    }
    const glm::vec3 firstMin = first.position - first.size * 0.5f;
    const glm::vec3 firstMax = first.position + first.size * 0.5f;
    const glm::vec3 secondMin = second.position - second.size * 0.5f;
    const glm::vec3 secondMax = second.position + second.size * 0.5f;
    glm::vec3 minimum;
    glm::vec3 maximum;
    if (operation == StudioSolidOperation::Union)
    {
        minimum = glm::min(firstMin, secondMin);
        maximum = glm::max(firstMax, secondMax);
    }
    else if (operation == StudioSolidOperation::Intersect)
    {
        minimum = glm::max(firstMin, secondMin);
        maximum = glm::min(firstMax, secondMax);
        if (glm::any(glm::lessThanEqual(maximum, minimum)))
        {
            error = "The selected shapes do not overlap";
            return false;
        }
    }
    else
    {
        minimum = firstMin;
        maximum = firstMax;
    }
    const glm::vec3 extent = maximum - minimum;
    if (!std::isfinite(extent.x) || !std::isfinite(extent.y) ||
        !std::isfinite(extent.z) || glm::any(glm::lessThanEqual(extent, glm::vec3(0.0f))) ||
        glm::any(glm::greaterThan(extent, glm::vec3(MaxMeshExtent))))
    {
        error = "Solid operation has invalid bounds";
        return false;
    }
    int divisions[3];
    const float longest = std::max({extent.x, extent.y, extent.z});
    for (int axis = 0; axis < 3; ++axis)
        divisions[axis] = std::clamp(
            static_cast<int>(std::round(16.0f * extent[axis] / longest)), 1, 16);
    const std::size_t cellCount = static_cast<std::size_t>(divisions[0]) *
                                  divisions[1] * divisions[2];
    std::vector<std::uint8_t> occupied(cellCount, 0);
    auto cellIndex = [&](int x, int y, int z)
    {
        return static_cast<std::size_t>(x) +
            static_cast<std::size_t>(divisions[0]) *
                (static_cast<std::size_t>(y) +
                 static_cast<std::size_t>(divisions[1]) * z);
    };
    auto inside = [](const glm::vec3& point, const glm::vec3& lo,
                     const glm::vec3& hi)
    {
        return point.x >= lo.x && point.x <= hi.x &&
               point.y >= lo.y && point.y <= hi.y &&
               point.z >= lo.z && point.z <= hi.z;
    };
    for (int z = 0; z < divisions[2]; ++z)
    for (int y = 0; y < divisions[1]; ++y)
    for (int x = 0; x < divisions[0]; ++x)
    {
        glm::vec3 center;
        center.x = minimum.x + (x + 0.5f) * extent.x / divisions[0];
        center.y = minimum.y + (y + 0.5f) * extent.y / divisions[1];
        center.z = minimum.z + (z + 0.5f) * extent.z / divisions[2];
        const bool a = inside(center, firstMin, firstMax);
        const bool b = inside(center, secondMin, secondMax);
        const bool keep = operation == StudioSolidOperation::Union ? (a || b) :
            operation == StudioSolidOperation::Subtract ? (a && !b) : (a && b);
        occupied[cellIndex(x, y, z)] = keep ? 1 : 0;
    }

    std::vector<StudioMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    constexpr int directions[6][3] = {
        {-1, 0, 0}, {1, 0, 0}, {0, -1, 0},
        {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    for (int z = 0; z < divisions[2]; ++z)
    for (int y = 0; y < divisions[1]; ++y)
    for (int x = 0; x < divisions[0]; ++x)
    {
        if (!occupied[cellIndex(x, y, z)])
            continue;
        const float x0 = minimum.x + x * extent.x / divisions[0];
        const float x1 = minimum.x + (x + 1) * extent.x / divisions[0];
        const float y0 = minimum.y + y * extent.y / divisions[1];
        const float y1 = minimum.y + (y + 1) * extent.y / divisions[1];
        const float z0 = minimum.z + z * extent.z / divisions[2];
        const float z1 = minimum.z + (z + 1) * extent.z / divisions[2];
        const glm::vec3 corners[6][4] = {
            {{x0,y0,z0},{x0,y0,z1},{x0,y1,z1},{x0,y1,z0}},
            {{x1,y0,z0},{x1,y1,z0},{x1,y1,z1},{x1,y0,z1}},
            {{x0,y0,z0},{x1,y0,z0},{x1,y0,z1},{x0,y0,z1}},
            {{x0,y1,z0},{x0,y1,z1},{x1,y1,z1},{x1,y1,z0}},
            {{x0,y0,z0},{x0,y1,z0},{x1,y1,z0},{x1,y0,z0}},
            {{x0,y0,z1},{x1,y0,z1},{x1,y1,z1},{x0,y1,z1}},
        };
        for (int face = 0; face < 6; ++face)
        {
            const int nx = x + directions[face][0];
            const int ny = y + directions[face][1];
            const int nz = z + directions[face][2];
            if (nx >= 0 && nx < divisions[0] && ny >= 0 &&
                ny < divisions[1] && nz >= 0 && nz < divisions[2] &&
                occupied[cellIndex(nx, ny, nz)])
                continue;
            if (vertices.size() + 4 > MaxMeshVertices ||
                indices.size() + 6 > MaxMeshIndices)
            {
                error = "Solid operation exceeds the mesh complexity limit";
                return false;
            }
            const std::uint32_t start = static_cast<std::uint32_t>(vertices.size());
            const glm::vec3 normal(directions[face][0], directions[face][1],
                                   directions[face][2]);
            for (int corner = 0; corner < 4; ++corner)
            {
                StudioMeshVertex vertex;
                vertex.position = corners[face][corner];
                vertex.normal = normal;
                vertex.uv = {corner == 1 || corner == 2 ? 1.0f : 0.0f,
                             corner >= 2 ? 1.0f : 0.0f};
                vertices.push_back(vertex);
            }
            indices.insert(indices.end(), {start, start + 1, start + 2,
                                           start, start + 2, start + 3});
        }
    }
    glm::vec3 dimensions;
    if (!NormalizeGeometry(vertices, indices, dimensions, error))
        return false;
    StudioMeshAsset encoded;
    if (!EncodeStudioMesh(name, "CSG", vertices, indices, encoded, error))
        return false;
    StudioPart result;
    result.name = name;
    result.meshName = name;
    result.position = (minimum + maximum) * 0.5f;
    result.size = glm::max(maximum - minimum, glm::vec3(0.05f));
    result.color = first.color;
    result.material = first.material;
    result.texture = first.texture;
    asset = std::move(encoded);
    part = std::move(result);
    return true;
}

float SampleStudioTerrainHeight(const StudioTerrain& terrain,
                                float worldX, float worldZ)
{
    const float x = std::clamp(worldX + TerrainHalfSize, 0.0f,
                               static_cast<float>(StudioTerrain::CellResolution));
    const float z = std::clamp(worldZ + TerrainHalfSize, 0.0f,
                               static_cast<float>(StudioTerrain::CellResolution));
    const int x0 = static_cast<int>(std::floor(x));
    const int z0 = static_cast<int>(std::floor(z));
    const int x1 = std::min(x0 + 1, StudioTerrain::Resolution - 1);
    const int z1 = std::min(z0 + 1, StudioTerrain::Resolution - 1);
    const float tx = x - x0;
    const float tz = z - z0;
    auto height = [&](int hx, int hz)
    {
        return terrain.heights[static_cast<std::size_t>(
            hz * StudioTerrain::Resolution + hx)];
    };
    return glm::mix(glm::mix(height(x0, z0), height(x1, z0), tx),
                    glm::mix(height(x0, z1), height(x1, z1), tx), tz);
}

void ApplyStudioTerrainBrush(StudioTerrain& terrain, StudioTerrainBrush brush,
                             float worldX, float worldZ, float strength,
                             float radius, std::uint8_t paintIndex)
{
    if (!terrain.enabled || !std::isfinite(worldX) || !std::isfinite(worldZ) ||
        !std::isfinite(strength) || !std::isfinite(radius) || radius <= 0.0f)
        return;
    const float centerX = worldX + TerrainHalfSize;
    const float centerZ = worldZ + TerrainHalfSize;
    if (brush == StudioTerrainBrush::Paint)
    {
        if (paintIndex >= TerrainPalette.size())
            return;
        for (int z = 0; z < StudioTerrain::CellResolution; ++z)
        for (int x = 0; x < StudioTerrain::CellResolution; ++x)
        {
            const float dx = x + 0.5f - centerX;
            const float dz = z + 0.5f - centerZ;
            if (dx * dx + dz * dz <= radius * radius)
                terrain.paint[static_cast<std::size_t>(
                    z * StudioTerrain::CellResolution + x)] = paintIndex;
        }
        return;
    }
    for (int z = 0; z < StudioTerrain::Resolution; ++z)
    for (int x = 0; x < StudioTerrain::Resolution; ++x)
    {
        const float dx = x - centerX;
        const float dz = z - centerZ;
        const float distance = std::sqrt(dx * dx + dz * dz);
        if (distance > radius)
            continue;
        const float weight = 1.0f - distance / radius;
        const std::size_t index = static_cast<std::size_t>(
            z * StudioTerrain::Resolution + x);
        const float direction = brush == StudioTerrainBrush::Raise ? 1.0f : -1.0f;
        terrain.heights[index] = std::clamp(
            terrain.heights[index] + direction * strength * weight,
            TerrainMinHeight, TerrainMaxHeight);
    }
}

void BuildStudioTerrainGeometry(
    const StudioTerrain& terrain,
    std::array<std::vector<StudioMeshVertex>, 5>& vertices,
    std::array<std::vector<std::uint32_t>, 5>& indices)
{
    for (auto& items : vertices) items.clear();
    for (auto& items : indices) items.clear();
    if (!terrain.enabled)
        return;
    for (int z = 0; z < StudioTerrain::CellResolution; ++z)
    for (int x = 0; x < StudioTerrain::CellResolution; ++x)
    {
        const std::size_t cell = static_cast<std::size_t>(
            z * StudioTerrain::CellResolution + x);
        const std::size_t palette = std::min<std::size_t>(terrain.paint[cell], 4);
        const float x0 = static_cast<float>(x) - TerrainHalfSize;
        const float z0 = static_cast<float>(z) - TerrainHalfSize;
        const std::uint32_t start =
            static_cast<std::uint32_t>(vertices[palette].size());
        const glm::vec3 positions[4] = {
            {x0, terrain.heights[static_cast<std::size_t>(
                    z * StudioTerrain::Resolution + x)], z0},
            {x0 + 1.0f, terrain.heights[static_cast<std::size_t>(
                    z * StudioTerrain::Resolution + x + 1)], z0},
            {x0 + 1.0f, terrain.heights[static_cast<std::size_t>(
                    (z + 1) * StudioTerrain::Resolution + x + 1)], z0 + 1.0f},
            {x0, terrain.heights[static_cast<std::size_t>(
                    (z + 1) * StudioTerrain::Resolution + x)], z0 + 1.0f},
        };
        const float left = SampleStudioTerrainHeight(terrain, x0 - 0.5f, z0 + 0.5f);
        const float right = SampleStudioTerrainHeight(terrain, x0 + 1.5f, z0 + 0.5f);
        const float back = SampleStudioTerrainHeight(terrain, x0 + 0.5f, z0 - 0.5f);
        const float front = SampleStudioTerrainHeight(terrain, x0 + 0.5f, z0 + 1.5f);
        const glm::vec3 normal = glm::normalize(
            glm::vec3(left - right, 2.0f, back - front));
        for (int corner = 0; corner < 4; ++corner)
            vertices[palette].push_back({positions[corner], normal,
                {corner == 1 || corner == 2 ? 1.0f : 0.0f,
                 corner >= 2 ? 1.0f : 0.0f}});
        indices[palette].insert(indices[palette].end(),
            {start, start + 2, start + 1, start, start + 3, start + 2});
    }
}

bool ImportStudioHeightMap(const std::filesystem::path& path,
                           StudioTerrain& terrain, std::string& error)
{
    std::string contents;
    if (!ReadBoundedFile(path, contents, error))
        return false;
    std::size_t offset = 0;
    std::string token;
    if (!ParsePgmToken(contents, offset, token) || (token != "P2" && token != "P5"))
    {
        error = "Height maps must be PGM P2 or P5 images";
        return false;
    }
    const bool binary = token == "P5";
    std::string widthToken, heightToken, maxToken;
    int width = 0, height = 0, maxValue = 0;
    if (!ParsePgmToken(contents, offset, widthToken) ||
        !ParsePgmToken(contents, offset, heightToken) ||
        !ParsePgmToken(contents, offset, maxToken) ||
        !ParsePositiveInt(widthToken, width) ||
        !ParsePositiveInt(heightToken, height) ||
        !ParsePositiveInt(maxToken, maxValue) ||
        width < 2 || width > 129 || height < 2 || height > 129 ||
        maxValue > 65535 ||
        static_cast<std::size_t>(width) * height > 129 * 129)
    {
        error = "Height map dimensions must be 2..129 by 2..129 with max value up to 65535";
        return false;
    }
    const std::size_t sampleCount = static_cast<std::size_t>(width) * height;
    std::vector<std::uint32_t> samples;
    samples.reserve(sampleCount);
    if (binary)
    {
        if (offset >= contents.size() ||
            static_cast<unsigned char>(contents[offset]) > 0x20)
        {
            error = "P5 height map header is malformed";
            return false;
        }
        const char separator = contents[offset++];
        if (separator == '\r' && offset < contents.size() && contents[offset] == '\n')
            ++offset;
        const std::size_t bytesPerSample = maxValue < 256 ? 1 : 2;
        if (contents.size() - offset != sampleCount * bytesPerSample)
        {
            error = "P5 height map pixel data does not match its dimensions";
            return false;
        }
        for (std::size_t i = 0; i < sampleCount; ++i)
        {
            const unsigned int high =
                static_cast<unsigned char>(contents[offset++]);
            unsigned int value = high;
            if (bytesPerSample == 2)
                value = (high << 8) |
                    static_cast<unsigned char>(contents[offset++]);
            if (value > static_cast<unsigned int>(maxValue))
            {
                error = "Height map sample exceeds its declared maximum";
                return false;
            }
            samples.push_back(value);
        }
    }
    else
    {
        for (std::size_t i = 0; i < sampleCount; ++i)
        {
            if (!ParsePgmToken(contents, offset, token))
            {
                error = "P2 height map has too few pixel samples";
                return false;
            }
            int value = 0;
            if (!ParsePositiveInt(token, value) && token != "0")
            {
                error = "P2 height map contains an invalid pixel sample";
                return false;
            }
            if (!token.empty() && token[0] == '0')
                value = 0;
            if (value > maxValue)
            {
                error = "Height map sample exceeds its declared maximum";
                return false;
            }
            samples.push_back(static_cast<std::uint32_t>(value));
        }
        if (ParsePgmToken(contents, offset, token))
        {
            error = "P2 height map contains extra pixel samples";
            return false;
        }
    }
    StudioTerrain imported = terrain;
    imported.enabled = true;
    for (int z = 0; z < StudioTerrain::Resolution; ++z)
    for (int x = 0; x < StudioTerrain::Resolution; ++x)
    {
        const int sourceX = static_cast<int>(std::round(
            static_cast<float>(x) * (width - 1) /
            (StudioTerrain::Resolution - 1)));
        const int sourceY = static_cast<int>(std::round(
            static_cast<float>(z) * (height - 1) /
            (StudioTerrain::Resolution - 1)));
        const std::uint32_t sample =
            samples[static_cast<std::size_t>(sourceY * width + sourceX)];
        imported.heights[static_cast<std::size_t>(
            z * StudioTerrain::Resolution + x)] =
            TerrainMinHeight + (TerrainMaxHeight - TerrainMinHeight) *
                static_cast<float>(sample) / static_cast<float>(maxValue);
    }
    terrain = imported;
    return true;
}

bool ExportStudioHeightMap(const std::filesystem::path& path,
                           const StudioTerrain& terrain, std::string& error)
{
    if (!ValidateStudioTerrain(terrain, error))
        return false;
    std::error_code fileError;
    if (!path.parent_path().empty())
        std::filesystem::create_directories(path.parent_path(), fileError);
    if (fileError)
    {
        error = "Could not create height map folder: " + fileError.message();
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        error = "Could not open the height map for writing";
        return false;
    }
    file << "P5\n" << StudioTerrain::Resolution << " "
         << StudioTerrain::Resolution << "\n65535\n";
    for (float height : terrain.heights)
    {
        const auto value = static_cast<std::uint16_t>(std::lround(
            (height - TerrainMinHeight) /
            (TerrainMaxHeight - TerrainMinHeight) * 65535.0f));
        const char bytes[2] = {
            static_cast<char>((value >> 8) & 0xff),
            static_cast<char>(value & 0xff)};
        file.write(bytes, sizeof(bytes));
    }
    file.flush();
    if (!file)
    {
        error = "Could not write the height map";
        return false;
    }
    return true;
}
