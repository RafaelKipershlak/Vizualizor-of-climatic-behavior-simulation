
#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in float inTemperature;
layout(location = 2) in vec3 inVelocity;
layout(location = 3) in uint inPackedAttributes;

layout(location = 0) out float fragTemp;
layout(location = 1) out float fragSpeed;
layout(location = 2) flat out uint fragColorMapMode;
layout(location = 3) flat out float fragMinValue;
layout(location = 4) flat out float fragMaxValue;   
layout(location = 5) out float fragHumidity;
layout(location = 6) out float fragLatentHeat;

layout(set = 0, binding = 0) uniform CameraData
{
    mat4 projectionMatrix;
    mat4 viewMatrix;
} camera;

layout(push_constant) uniform ParticlePushConstants
{
    float renderScale;
    uint colorMapMode;
    float minValue;
    float maxValue;
} pc;

void main()
{
    vec3 scaledPosition = inPosition * pc.renderScale;

    vec4 viewPos = camera.viewMatrix * vec4(scaledPosition, 1.0);

    gl_Position = camera.projectionMatrix * viewPos;

    gl_PointSize = 8.0;

    fragTemp = inTemperature;
    fragSpeed = length(inVelocity);
    fragHumidity = float(inPackedAttributes & 0xFFu) / 255.0;
    fragLatentHeat = float((inPackedAttributes >> 16u) & 0xFFu) / 255.0;
    fragColorMapMode = pc.colorMapMode;
    fragMinValue = pc.minValue;
    fragMaxValue = pc.maxValue;
}
