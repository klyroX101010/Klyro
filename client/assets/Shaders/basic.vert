#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aTangent;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;
uniform mat4 lightSpaceMatrix;

out vec3 vWorldPosition;
out vec3 vNormal;
out vec2 vUv;
out vec4 vLightSpacePosition;

void main()
{
    vec4 worldPosition = model * vec4(aPosition, 1.0);
    vWorldPosition = worldPosition.xyz;
    vNormal = normalize(mat3(transpose(inverse(model))) * aNormal);
    vUv = aUv;
    vLightSpacePosition = lightSpaceMatrix * worldPosition;
    gl_Position = projection * view * worldPosition;
}
