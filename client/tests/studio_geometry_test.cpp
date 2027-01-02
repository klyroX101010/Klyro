#include "Studio/StudioGeometry.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace
{

std::string Base64(const std::string& input)
{
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    for (std::size_t i = 0; i < input.size(); i += 3)
    {
        const unsigned int a = static_cast<unsigned char>(input[i]);
        const unsigned int b = i + 1 < input.size()
            ? static_cast<unsigned char>(input[i + 1]) : 0;
        const unsigned int c = i + 2 < input.size()
            ? static_cast<unsigned char>(input[i + 2]) : 0;
        const unsigned int value = (a << 16) | (b << 8) | c;
        result.push_back(alphabet[(value >> 18) & 63]);
        result.push_back(alphabet[(value >> 12) & 63]);
        result.push_back(i + 1 < input.size() ? alphabet[(value >> 6) & 63] : '=');
        result.push_back(i + 2 < input.size() ? alphabet[value & 63] : '=');
    }
    return result;
}

void WriteBytes(const std::filesystem::path& path, const std::string& bytes)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    assert(file.good());
}

} // namespace

int main()
{
    const std::filesystem::path folder =
        std::filesystem::temp_directory_path() / "klyro-studio-geometry-tests";
    std::filesystem::create_directories(folder);
    std::string error;

    StudioTerrain terrain;
    terrain.enabled = true;
    ApplyStudioTerrainBrush(terrain, StudioTerrainBrush::Raise,
                            0.0f, 0.0f, 2.0f, 2.0f, 1);
    assert(std::abs(SampleStudioTerrainHeight(terrain, 0.0f, 0.0f) - 2.0f) < 0.001f);
    ApplyStudioTerrainBrush(terrain, StudioTerrainBrush::Paint,
                            0.0f, 0.0f, 1.0f, 1.0f, 2);
    assert(terrain.paint[16 * StudioTerrain::CellResolution + 16] == 2);
    std::array<std::vector<StudioMeshVertex>, 5> terrainVertices;
    std::array<std::vector<std::uint32_t>, 5> terrainIndices;
    BuildStudioTerrainGeometry(terrain, terrainVertices, terrainIndices);
    assert(!terrainVertices[0].empty());
    assert(!terrainVertices[2].empty());
    assert(terrainIndices[2].size() % 3 == 0);

    const std::filesystem::path pgmPath = folder / "height.pgm";
    WriteBytes(pgmPath, "P2\n2 2\n3\n0 1 2 3\n");
    StudioTerrain importedTerrain;
    assert(ImportStudioHeightMap(pgmPath, importedTerrain, error));
    assert(importedTerrain.enabled);
    assert(importedTerrain.heights.front() == -16.0f);
    assert(importedTerrain.heights.back() == 16.0f);
    const std::filesystem::path exportedPgm = folder / "exported.pgm";
    assert(ExportStudioHeightMap(exportedPgm, importedTerrain, error));
    StudioTerrain reimportedTerrain;
    assert(ImportStudioHeightMap(exportedPgm, reimportedTerrain, error));
    assert(std::abs(reimportedTerrain.heights.back() - 16.0f) < 0.001f);

    const std::filesystem::path fbxPath = folder / "two-triangles.fbx";
    WriteBytes(fbxPath,
        "; FBX 7.4.0 project file\n"
        "Geometry: 1, \"Geometry::Plane\", \"Mesh\" {\n"
        " Vertices: *12 { a: 0,0,0, 1,0,0, 1,1,0, 0,1,0 }\n"
        " PolygonVertexIndex: *6 { a: 0,1,-3, 0,2,-4 }\n"
        "}\n");
    StudioMeshAsset importedAsset;
    StudioPart importedPart;
    assert(ImportStudioMeshFile(fbxPath, "Plane", importedAsset,
                               importedPart, error));
    assert(importedAsset.sourceFormat == "FBX");
    assert(importedPart.meshName == "Plane");
    assert(importedAsset.assetId.rfind("local-sha256-", 0) == 0);
    std::vector<StudioMeshVertex> decodedVertices;
    std::vector<std::uint32_t> decodedIndices;
    assert(DecodeStudioMesh(importedAsset, decodedVertices, decodedIndices, error));
    assert(decodedVertices.size() == 4);
    assert(decodedIndices.size() == 6);

    StudioMeshAsset badAsset = importedAsset;
    badAsset.sha256[0] = badAsset.sha256[0] == '0' ? '1' : '0';
    assert(!ValidateStudioMeshAsset(badAsset, error));

    const std::filesystem::path gltfPath = folder / "triangle.gltf";
    std::string buffer;
    const float positions[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    buffer.append(reinterpret_cast<const char*>(positions), sizeof(positions));
    const std::string gltfPrefix =
        "{\"asset\":{\"version\":\"2.0\"},"
        "\"buffers\":[{\"byteLength\":36,\"uri\":\"data:application/octet-stream;base64,";
    const std::string gltfSuffix =
        "\"}],\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,"
        "\"byteLength\":36}],\"accessors\":[{\"bufferView\":0,"
        "\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
        "\"min\":[0,0,0],\"max\":[1,1,0]}],"
        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0}}]}],"
        "\"nodes\":[{\"mesh\":0}],\"scenes\":[{\"nodes\":[0]}],\"scene\":0}";
    WriteBytes(gltfPath, gltfPrefix + Base64(buffer) + gltfSuffix);
    StudioMeshAsset gltfAsset;
    StudioPart gltfPart;
    assert(ImportStudioMeshFile(gltfPath, "Triangle", gltfAsset, gltfPart, error));
    assert(gltfAsset.sourceFormat == "glTF");
    assert(gltfAsset.vertexCount == 3 && gltfAsset.indexCount == 3);
    std::string externalGltf = gltfPrefix.substr(0, gltfPrefix.find("data:")) +
        "mesh.bin" + gltfSuffix;
    WriteBytes(gltfPath, externalGltf);
    assert(!ImportStudioMeshFile(gltfPath, "External", gltfAsset, gltfPart, error));

    StudioPart first;
    first.name = "A";
    first.position = {0.0f, 0.0f, 0.0f};
    first.size = {2.0f, 2.0f, 2.0f};
    StudioPart second = first;
    second.name = "B";
    second.position = {1.0f, 0.0f, 0.0f};
    StudioMeshAsset solidAsset;
    StudioPart solidPart;
    assert(CreateStudioSolidResult(StudioSolidOperation::Intersect,
        first, second, "Intersection", solidAsset, solidPart, error));
    assert(solidPart.meshName == "Intersection");
    assert(std::abs(solidPart.size.x - 1.0f) < 0.001f);
    assert(CreateStudioSolidResult(StudioSolidOperation::Subtract,
        first, second, "Difference", solidAsset, solidPart, error));
    assert(CreateStudioSolidResult(StudioSolidOperation::Union,
        first, second, "Combined", solidAsset, solidPart, error));
    first.rotation.y = 20.0f;
    assert(!CreateStudioSolidResult(StudioSolidOperation::Union,
        first, second, "Invalid", solidAsset, solidPart, error));

    StudioProject project = CreateDefaultStudioProject();
    project.meshes.push_back(importedAsset);
    importedPart.name = "ImportedPlane";
    importedPart.meshName = importedAsset.name;
    project.parts.push_back(importedPart);
    project.terrain = importedTerrain;
    project.terrain.paint[0] = 3;
    project.terrain.waterEnabled = true;
    project.terrain.waterLevel = 4.0f;
    StudioProject roundTrip;
    assert(StudioProject::FromJson(project.ToJson(), roundTrip, error));
    assert(roundTrip.meshes.size() == 1);
    assert(roundTrip.meshes[0].assetId == importedAsset.assetId);
    assert(roundTrip.parts.back().meshName == importedAsset.name);
    assert(roundTrip.terrain.enabled && roundTrip.terrain.waterEnabled);
    assert(roundTrip.terrain.paint[0] == 3);
    assert(roundTrip.terrain.waterLevel == 4.0f);

    nlohmann::json legacy = CreateDefaultStudioProject().ToJson();
    legacy.erase("terrain");
    legacy.erase("meshes");
    for (auto& item : legacy["parts"])
        item.erase("meshName");
    assert(StudioProject::FromJson(legacy, roundTrip, error));
    assert(!roundTrip.terrain.enabled && roundTrip.meshes.empty());

    std::string oversized(8 * 1024 * 1024 + 1, 'x');
    const std::filesystem::path oversizedPath = folder / "oversized.fbx";
    WriteBytes(oversizedPath, oversized);
    assert(!ImportStudioMeshFile(
        oversizedPath, "TooLarge", gltfAsset, gltfPart, error));

    std::filesystem::remove_all(folder);
}
