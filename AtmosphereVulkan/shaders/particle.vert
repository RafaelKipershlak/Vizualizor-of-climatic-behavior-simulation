
#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in float inTemperature;
layout(location = 2) in vec3 inVelocity;
layout(location = 3) in uint inPackedAttributes;

layout(location = 0) out float fragTemp;
layout(location = 1) out float fragSpeed;

layout(set = 0, binding = 0) uniform CameraData
{
    mat4 projectionMatrix;
    mat4 viewMatrix;
} camera;

layout(push_constant) uniform ParticlePushConstants
{
    float renderScale;
} pc;

void main()
{
    vec3 scaledPosition = inPosition * pc.renderScale;

    vec4 viewPos = camera.viewMatrix * vec4(scaledPosition, 1.0);

    gl_Position = camera.projectionMatrix * viewPos;

    gl_PointSize = 8.0;

    fragTemp = inTemperature;
    fragSpeed = length(inVelocity);
}
