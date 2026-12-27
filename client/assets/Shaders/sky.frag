#version 330 core

uniform mat4 invProjection;
uniform mat4 invView;
uniform vec3 sunDir;
uniform float time;
uniform vec3 zenithColor;
uniform vec3 midColor;
uniform vec3 horizonColor;
uniform vec3 sunColor;
uniform float sunSize;

in vec2 vNdc;

out vec4 FragColor;

void main()
{
    vec4 viewPosition = invProjection * vec4(vNdc, 1.0, 1.0);
    vec3 direction = normalize((invView * vec4(viewPosition.xyz, 0.0)).xyz);
    float height = clamp(direction.y, 0.0, 1.0);

    // Starts at the fog colour on the horizon, so distant ground blends into the sky.
    vec3 sky = mix(horizonColor, midColor, smoothstep(0.0, 0.30, height));
    sky = mix(sky, zenithColor, smoothstep(0.25, 0.90, height));

    float facing = max(dot(direction, sunDir), 0.0);
    float disc = smoothstep(cos(radians(sunSize + 0.3)), cos(radians(sunSize)), facing);
    float glow = pow(facing, 24.0) * 0.22;
    sky = mix(sky, sunColor, clamp(disc * 0.85 + glow, 0.0, 1.0));
    FragColor = vec4(sky, 1.0);
}
