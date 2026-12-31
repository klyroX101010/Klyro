
#version 330 core

in vec3 vWorldPosition;
in vec3 vNormal;
in vec2 vUv;
in vec4 vLightSpacePosition;

out vec4 FragColor;

uniform vec3 viewPos;
uniform vec3 lightDir;
uniform vec3 sunColor;
uniform vec3 skyColor;
uniform vec3 groundColor;
uniform vec3 fogColor;
uniform float fogDensity;
uniform float fill;

uniform vec3 color;
uniform float alpha;
uniform float specStrength;
uniform float shininess;
uniform float checker;
uniform float alphaCutoff;
uniform int pattern;
uniform float emissive;

uniform sampler2D baseColorMap;
uniform sampler2D normalMap;
uniform sampler2D metalRoughMap;
uniform sampler2D shadowMap;

uniform int hasBaseColorMap;
uniform int hasNormalMap;
uniform int hasMetalRoughMap;
uniform int useOcclusion;

uniform float detail;   // 1 = world block: add voxel-style speckle and contact shading

float hash(vec3 p)
{
    p = fract(p * 0.3183099 + vec3(0.1, 0.2, 0.3));
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float noise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(vec3(i, 1.0)), hash(vec3(i + vec2(1.0, 0.0), 1.0)), f.x),
               mix(hash(vec3(i + vec2(0.0, 1.0), 1.0)), hash(vec3(i + 1.0, 1.0)), f.x), f.y);
}

// Square "pixels" of light and dark. Fades out far away so it does not shimmer.
float speckle(vec3 p, float cellsPerUnit)
{
    vec3 q = p * cellsPerUnit;
    float fade = 1.0 - smoothstep(0.35, 1.0, length(fwidth(q)));
    return (hash(floor(q)) - 0.5) * fade;
}

float shadowAmount(vec4 lightPosition, float facing)
{
    vec3 projection = lightPosition.xyz / lightPosition.w;
    projection = projection * 0.5 + 0.5;
    if (projection.z > 1.0 || projection.x < 0.0 || projection.x > 1.0 ||
        projection.y < 0.0 || projection.y > 1.0)
        return 0.0;

    vec2 texelSize = 1.0 / vec2(textureSize(shadowMap, 0));
    float shadow = 0.0;
    float bias = max(0.0006 * (1.0 - facing), 0.00015);
    for (int x = -1; x <= 1; ++x)
    {
        for (int y = -1; y <= 1; ++y)
        {
            float closest = texture(shadowMap, projection.xy +
                                    vec2(float(x), float(y)) * texelSize).r;
            shadow += projection.z - bias > closest ? 1.0 : 0.0;
        }
    }
    return shadow / 9.0;
}

void main()
{
    vec3 albedo = color;
    if (hasBaseColorMap != 0)
        albedo *= pow(texture(baseColorMap, vUv).rgb, vec3(2.2));

    vec3 normal = normalize(vNormal);
    // Grass: the flat fallback ground gets patches of lighter, darker and earthy tones.
    if (checker > 0.5)
    {
        vec2 ground = vWorldPosition.xz;
        float earth = smoothstep(0.62, 0.82, noise(ground * 0.23));
        albedo = mix(albedo, vec3(0.44, 0.36, 0.24), earth * 0.55);
        albedo *= 0.90 + 0.20 * noise(ground * 0.9);
        albedo *= 1.0 + 0.16 * speckle(vec3(ground.x, 0.5, ground.y), 5.0);
    }
    // Blocks (grass, dirt, stone...): small colour variation that keeps their own colour.
    if (detail > 0.5)
    {
        vec3 inside = vWorldPosition - normal * 0.01;
        albedo *= 1.0 + 0.14 * speckle(inside, 6.0) + 0.08 * speckle(inside, 2.0);
    }
    // Studio textures: simple repeatable patterns drawn from the cube UVs.
    if (pattern == 1)
    {
        vec2 cell = floor(vUv * 4.0);
        albedo *= 1.0 - 0.42 * mod(cell.x + cell.y, 2.0);
    }
    else if (pattern == 2)
    {
        float stripe = step(0.5, fract(vUv.x * 6.0));
        albedo *= 1.0 - 0.35 * stripe;
    }
    else if (pattern == 3)
    {
        float row = floor(vUv.y * 4.0);
        float bx = fract(vUv.x * 3.0 + mod(row, 2.0) * 0.5);
        float by = fract(vUv.y * 4.0);
        float mortar = max(
            max(step(bx, 0.06), step(0.94, bx)),
            max(step(by, 0.08), step(0.92, by)));
        albedo *= 1.0 - 0.45 * mortar;
    }
    else if (pattern == 4)
    {
        vec2 tile = fract(vUv * 5.0);
        float grout = max(
            max(step(tile.x, 0.07), step(0.93, tile.x)),
            max(step(tile.y, 0.07), step(0.93, tile.y)));
        albedo *= 1.0 - 0.5 * grout;
    }
    else if (pattern == 5)
    {
        float grain = 0.5 + 0.5 * sin(vUv.x * 26.0 + sin(vUv.y * 9.0) * 2.2);
        albedo *= 0.78 + 0.22 * grain;
    }

    // lightDir points from the surface towards the sun.
    vec3 light = normalize(lightDir);
    float diffuse = max(dot(normal, light), 0.0);
    float shadow = shadowAmount(vLightSpacePosition, diffuse);
    float direct = mix(diffuse, fill, shadow);

    vec3 viewDirection = normalize(viewPos - vWorldPosition);
    vec3 halfVector = normalize(light + viewDirection);
    float specular = pow(max(dot(normal, halfVector), 0.0), max(shininess, 1.0)) * specStrength
                     * (1.0 - shadow) * step(0.001, diffuse);

    // Surfaces facing up see the sky, surfaces facing down see light off the ground.
    vec3 ambient = mix(groundColor, skyColor, normal.y * 0.5 + 0.5);
    // Soft ambient occlusion where the sides of blocks and characters meet the ground.
    float side = 1.0 - abs(normal.y);
    ambient *= 1.0 - 0.25 * side * (1.0 - smoothstep(0.0, 0.7, vWorldPosition.y));
    vec3 lit = albedo * (ambient + sunColor * direct) + sunColor * specular + albedo * emissive;

    // Roll off the brightest tones so sunlit faces keep their colour.
    vec3 over = max(lit - 0.8, 0.0);
    lit = min(lit, vec3(0.8)) + 0.2 * (1.0 - exp(-over * 5.0));

    float distanceToCamera = length(viewPos - vWorldPosition);
    float fog = 1.0 - exp(-fogDensity * fogDensity * distanceToCamera * distanceToCamera);
    lit = mix(lit, fogColor, clamp(fog, 0.0, 1.0));

    FragColor = vec4(lit, alpha);
}
