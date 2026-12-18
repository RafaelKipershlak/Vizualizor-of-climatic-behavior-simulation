#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vulkan/vulkan.h>
#include "Camera.h"
#include "ParticleFormat.h"

struct Vertex
{
    float x;
    float y;

    float r;
    float g;
    float b;
};

struct VertexCube
{
    float x;
    float y;
    float z;
};

struct VertexSphere
{
    float x, y, z;
    float nx, ny, nz;
};

struct CameraUniform
{
    Camera::Mat4 projection;
    Camera::Mat4 view;
};

static_assert(sizeof(CameraUniform) == 128);

struct PushConstants
{
    Camera::Mat4 model;
};

static_assert(sizeof(PushConstants) == 64);

struct ParticlePushConstants
{
    float renderScale;
    uint32_t colorMapMode;
    float minValue;
    float maxValue;
};

static_assert(sizeof(ParticlePushConstants) == 16);

// =========================================================================
// 1. EarthVertex (3D Globe Mesh)
// =========================================================================
struct EarthVertex
{
    float pos[3];
    float normal[3];
    float uv[2];

    static VkVertexInputBindingDescription getBindingDescription()
    {
        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(EarthVertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        return binding;
    }

    static std::array<VkVertexInputAttributeDescription, 3> getAttributeDescriptions()
    {
        std::array<VkVertexInputAttributeDescription, 3> attrs{};

        attrs[0].binding = 0;
        attrs[0].location = 0;
        attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attrs[0].offset = offsetof(EarthVertex, pos);

        attrs[1].binding = 0;
        attrs[1].location = 1;
        attrs[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        attrs[1].offset = offsetof(EarthVertex, normal);

        attrs[2].binding = 0;
        attrs[2].location = 2;
        attrs[2].format = VK_FORMAT_R32G32_SFLOAT;
        attrs[2].offset = offsetof(EarthVertex, uv);

        return attrs;
    }
};

// =========================================================================
// Particle Vertex Input (48-byte Particle)
// =========================================================================
struct ParticleVertexInput
{
    /**
     * @brief Creates the vertex buffer binding description for particles.
     *
     * @return VkVertexInputBindingDescription Configured particle binding.
     */
    static VkVertexInputBindingDescription getBindingDescription()
    {
        VkVertexInputBindingDescription binding{};

        binding.binding = 0;
        binding.stride = sizeof(Particle);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        return binding;
    }

    /**
     * @brief Creates the vertex attribute descriptions for particle rendering.
     *
     * @return std::array<VkVertexInputAttributeDescription, 4>
     *         Descriptions for position, temperature, velocity,
     *         and packed attributes.
     */
    static std::array<VkVertexInputAttributeDescription, 4>
        getAttributeDescriptions()
    {
        std::array<VkVertexInputAttributeDescription, 4> attrs{};

        // Location 0: Position
        attrs[0].binding = 0;
        attrs[0].location = 0;
        attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attrs[0].offset = offsetof(Particle, position);

        // Location 1: Temperature
        attrs[1].binding = 0;
        attrs[1].location = 1;
        attrs[1].format = VK_FORMAT_R32_SFLOAT;
        attrs[1].offset = offsetof(Particle, temperature);

        // Location 2: Velocity
        attrs[2].binding = 0;
        attrs[2].location = 2;
        attrs[2].format = VK_FORMAT_R32G32B32_SFLOAT;
        attrs[2].offset = offsetof(Particle, velocity);

        // Location 3: Packed attributes
        attrs[3].binding = 0;
        attrs[3].location = 3;
        attrs[3].format = VK_FORMAT_R32_UINT;
        attrs[3].offset = offsetof(Particle, packedAttributes);

        return attrs;
    }
};

// =========================================================================
// 3. CoarseWater (Strictly 48-byte std430 layout for coarse-water data .bin mmap & GPU SSBOs)
// =========================================================================
struct alignas(16) CoarseWater
{
    // 16 bytes
    int32_t ix;
    int32_t iy;
    int32_t iz;
    float qLiquid;

    // 16 bytes
    float velocity[3];
    float temperature;

    // 16 bytes
    float dropSize;
    //float reserved[3];
};

static_assert(sizeof(CoarseWater) == 48);
static_assert(alignof(CoarseWater) == 16);
static_assert(offsetof(CoarseWater, iy) == 4);
static_assert(offsetof(CoarseWater, iz) == 8);
static_assert(offsetof(CoarseWater, qLiquid) == 12);
static_assert(offsetof(CoarseWater, velocity) == 16);
static_assert(offsetof(CoarseWater, temperature) == 28);
static_assert(offsetof(CoarseWater, dropSize) == 32);

struct alignas(16) CoarseWaterFileHeader
{
    uint32_t magic;
    uint32_t version;
    uint32_t particleCount;
    uint32_t frame;

    float time;
    float gridStep;
};

static_assert(sizeof(CoarseWaterFileHeader) == 32);

// =========================================================================
// 4. ComputeOutputMeta (Indirect Draw Command + Live Viewport Histograms)
// =========================================================================
struct alignas(16) ComputeOutputMeta
{
    // First 16 bytes match VkDrawIndirectCommand at offset 0
    uint32_t vertexCount = 0;   // Atomically incremented by Compute Shader for visible particles
    uint32_t instanceCount = 1;
    uint32_t firstVertex = 0;
    uint32_t firstInstance = 0;

    // Real-time viewport analytics bins (32 bins each) for the Info & Analytics Panel
    uint32_t tempHistogram[32]{};
    uint32_t windSpeedHistogram[32]{};
    uint32_t humidityHistogram[32]{};
    uint32_t altitudeTempSum[32]{};
    uint32_t altitudeParticleCount[32]{};
};
static_assert(sizeof(ComputeOutputMeta) == 16 + (5 * 32 * 4), "ComputeOutputMeta layout mismatch.");

// =========================================================================
// 5. FrameUniforms (Per-frame UBO shared by Compute & Graphics shaders)
// =========================================================================
struct alignas(16) FrameUniforms
{
    float    viewProj[16];          // Column-major 4x4 View-Projection matrix (64 bytes)
    float    cameraPosAndFOV[4];    // xyz = Camera Pos, w = FOV               (16 bytes)
    float    frustumPlanes[6][4];   // 6 frustum planes for Compute Culling    (96 bytes)

    float    alpha = 0.0f;          // Temporal interpolation factor [0.0, 1.0]
    float    particleSize = 2.5f;   // From Left UI Panel
    float    opacity = 0.75f;       // From Left UI Panel
    float    minAltitudeKm = 0.0f;  // From Bottom-Right UI Panel

    float    maxAltitudeKm = 80.0f; // From Bottom-Right UI Panel
    uint32_t activeLayerMask = 0;   // 9-bit bitmask for the 9 Atmospheric Phenomena checkboxes
    uint32_t colorMapMode = 0;      // 0 = Temp, 1 = WindSpeed, 2 = Humidity, 3 = LatentHeat
    float    lodDist1 = 0.0f;       // d1 threshold for LOD1

    float    lodDist2 = 0.0f;       // d2 threshold for LOD2
    float    _pad[3]{};             // Explicit padding to 224 bytes (multiple of 16 for std140)
};
static_assert(sizeof(FrameUniforms) % 16 == 0, "FrameUniforms must be a multiple of 16 bytes for std140.");