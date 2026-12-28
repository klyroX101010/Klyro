#include "Material.h"
#include "Shader.h"

void Material::Apply(const Shader& shader) const
{
    shader.SetVec3("color", color);
    shader.SetFloat("alpha", alpha);
    shader.SetFloat("specStrength", specStrength);
    shader.SetFloat("shininess", shininess);
    shader.SetFloat("checker", checker);
    shader.SetFloat("alphaCutoff", alphaCutoff);
    shader.SetInt("pattern", pattern);
    shader.SetFloat("emissive", emissive);

    // Texture units: 0 = base colour, 1 = normal map, 2 = metal/roughness
    shader.SetInt("baseColorMap", 0);
    shader.SetInt("normalMap", 1);
    shader.SetInt("metalRoughMap", 2);

    shader.SetInt("hasBaseColorMap", baseColor ? 1 : 0);
    shader.SetInt("hasNormalMap", normal ? 1 : 0);
    shader.SetInt("hasMetalRoughMap", metalRough ? 1 : 0);
    shader.SetInt("useOcclusion", useOcclusion ? 1 : 0);

    if (baseColor) baseColor->Bind(0);
    if (normal) normal->Bind(1);
    if (metalRough) metalRough->Bind(2);
}