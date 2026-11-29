#version 450

// 1. Inputs: one 32-byte Particle read from your Vertex Buffer
layout(location = 0) in vec3 inPosition;   // VK_FORMAT_R32G32B32_SFLOAT
layout(location = 1) in float inTemperature;  // VK_FORMAT_R32_SFLOAT
layout(location = 2) in vec3 inVelocity;   // VK_FORMAT_R32G32B32_SFLOAT
layout(location = 3) in uint inPackedAttributes;  // VK_FORMAT_R32_UINT

// 2. Outputs: values sent forward to particle.frag
layout(location = 0) out float fragTemp;
layout(location = 1) out float fragSpeed;

// 3. Uniform Buffer: the exact same Camera UBO already used by sphere.vert
layout(set = 0, binding = 0) uniform CameraData
{
    mat4 projectionMatrix;
    mat4 viewMatrix;
} camera;

// 4. Main body: runs once for every particle in the buffer
void main()
{
    // Move the particle from 3D world coordinates -> camera space -> 2D screen space
    vec4 viewPos = camera.viewMatrix * vec4(inPosition, 1.0);
    gl_Position  = camera.projectionMatrix * viewPos;

    // Tell Vulkan how large (in pixels) to draw this point
    gl_PointSize = 4.0;

    // Hand temperature and wind speed to the fragment shader for coloring
    fragTemp  = inTemperature;
    fragSpeed = length(inVelocity);
}