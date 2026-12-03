
#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

// Binary file header: 48 bytes
struct FrameHeader {
    uint32_t magicNumber = 0x434C494D; // "CLIM"
    uint32_t version = 1;
    uint64_t timestampUnix = 0;
    uint32_t particleCount = 0;
    uint32_t gridCellCount = 0;
    float minTemp = 0.0f;
    float maxTemp = 0.0f;
    uint32_t reserved[4]{};
};

// One particle: 32 bytes
struct alignas(16) Particle {
    float position[3];
    float temperature;
    float velocity[3];
    uint32_t packedAttributes;
};

// Verify the binary format at compile time
static_assert(std::is_standard_layout_v<FrameHeader>);
static_assert(sizeof(FrameHeader) == 48);

static_assert(std::is_standard_layout_v<Particle>);
static_assert(sizeof(Particle) == 32);

static_assert(offsetof(Particle, position) == 0);
static_assert(offsetof(Particle, temperature) == 12);
static_assert(offsetof(Particle, velocity) == 16);
static_assert(offsetof(Particle, packedAttributes) == 28);
