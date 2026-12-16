#version 450

// 1. Inputs: received from particle.vert (location numbers must match!)
layout(location = 0) in float fragTemp;
layout(location = 1) in float fragSpeed;
layout(location = 2) flat in uint fragColorMapMode;
layout(location = 3) flat in float fragMinValue;
layout(location = 4) flat in float fragMaxValue;
layout(location = 5) in float fragHumidity;
layout(location = 6) in float fragLatentHeat;

// 2. Output: final RGBA pixel color written to the window
layout(location = 0) out vec4 outColor;

// 3. Helper function: maps temperature (-60°C to +60°C) to a scientific color scale
vec3 scalarToColor(float value)
{
    float range = max(fragMaxValue - fragMinValue, 0.000001);
    float t = clamp((value - fragMinValue) / range, 0.0, 1.0);

    vec3 cold = vec3(0.1, 0.3, 1.0); // Deep blue
    vec3 cool = vec3(0.0, 0.9, 0.9); // Cyan
    vec3 warm = vec3(1.0, 0.9, 0.1); // Yellow
    vec3 hot  = vec3(1.0, 0.2, 0.1); // Red

    if (t < 0.33)
        return mix(cold, cool, t / 0.33);
    else if (t < 0.66)
        return mix(cool, warm, (t - 0.33) / 0.33);
    else
        return mix(warm, hot, (t - 0.66) / 0.34);
}

// 4. Main body: runs once for every pixel inside the particle's 4x4 square
void main()
{
    // gl_PointCoord is (0,0) at the top-left of the square and (1,1) at the bottom-right.
    // Subtracting 0.5 shifts (0,0) to the exact center of the square.
    vec2 offset = gl_PointCoord - vec2(0.5);
    float distFromCenter = length(offset);

    // Throw away pixels outside radius 0.5 so the square becomes a circle
    if (distFromCenter > 0.5)
    {
        discard;
    }

    // Smoothly fade opacity near the rim so particles look like soft glowing dots
    float softEdge = 1.0 - smoothstep(0.25, 0.5, distFromCenter);

    float value = fragTemp;

    if (fragColorMapMode == 1u)
    {
        value = fragSpeed;
    }
    else if (fragColorMapMode == 2u)
    {
        value = fragHumidity;
    }
    else if (fragColorMapMode == 3u)
    {
        value = fragLatentHeat;
    }

    vec3 color = scalarToColor(value);

    float alpha = softEdge * 0.75;

    outColor = vec4(color, alpha);
}