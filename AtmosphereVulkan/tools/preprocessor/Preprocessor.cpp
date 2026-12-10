#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include "../../src/ParticleFormat.h"
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr float PI = 3.14159265358979323846f;

// Pack 4 normalized atmospheric attributes into 1 uint32_t (4 bytes)
static uint32_t packAttributes(float humidityNorm, float cloudWaterNorm,
    float latentHeatNorm, uint8_t phaseFlags) {
    auto toByte = [](float v) -> uint32_t {
        return static_cast<uint32_t>(std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f));
        };
    return (toByte(humidityNorm) << 0) |
        (toByte(cloudWaterNorm) << 8) |
        (toByte(latentHeatNorm) << 16) |
        (static_cast<uint32_t>(phaseFlags) << 24);
}

// =========================================================================
// Advisor Coordinate System Helpers
// Matches simulation.cpp & trajectory-visualizer.cpp:
//   lat = asin(-z / r)   -> -z is North Pole (+90 deg)
//   lon = atan2(y, -x)   -> -x is Prime Meridian (0 deg)
// =========================================================================
struct Vec3 {
    float x, y, z;
};

static Vec3 sphericalToCartesian(float r, float lat, float lon) {
    float cosLat = std::cos(lat);
    return {
        -r * cosLat * std::cos(lon),
         r * cosLat * std::sin(lon),
        -r * std::sin(lat)
    };
}

static void cartesianToSpherical(const Vec3& p, float& r, float& lat, float& lon) {
    r = std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z);
    if (r < 1e-6f) {
        lat = 0.0f;
        lon = 0.0f;
        return;
    }
    float sinLat = std::clamp(-p.z / r, -1.0f, 1.0f);
    lat = std::asin(sinLat);
    lon = std::atan2(p.y, -p.x);
}

// =========================================================================
// Synthetic 3-Cell Atmospheric Circulation Model
// Models Hadley (0-30°), Ferrel (30-60°), and Polar (60-90°) cells
// in the advisor's dimensionless units (R=30, H=40, T in [0.1,10], q in [0,0.1])
// =========================================================================
struct SyntheticParticle {
    float r, lat, lon;
    int   type;
};

struct ClimateSample {
    Vec3     pos;
    Vec3     vel;
    float    T;
    float    q;
    uint32_t packed;
};

static ClimateSample evaluateClimateField(const SyntheticParticle& sp, float R, float H, float time) {
    float hNorm = std::clamp((sp.r - R) / H, 0.0f, 1.0f);
    float absLat = std::abs(sp.lat);

    // 1. 3-Cell Overturning (Hadley: 0-30°, Ferrel: 30-60°, Polar: 60-90°)
    float cellPhase = 6.0f * sp.lat;
    float vMeridional = -1.2f * std::sin(cellPhase) * std::cos(PI * hNorm);
    float vVertical = 0.6f * std::cos(cellPhase) * std::sin(PI * hNorm);

    // 2. Zonal Winds (Trade Winds, Mid-Latitude Westerlies + Jet Stream, Polar Easterlies)
    float vZonal = 0.0f;
    if (absLat < PI / 6.0f) {
        vZonal = -2.0f * std::cos(3.0f * absLat) * (1.0f - 1.5f * hNorm);
    }
    else if (absLat < PI / 3.0f) {
        float jet = std::sin(3.0f * (absLat - PI / 6.0f));
        vZonal = (2.2f + 2.8f * std::exp(-std::pow((hNorm - 0.65f) / 0.25f, 2.0f))) * jet;
    }
    else {
        vZonal = -1.5f * std::cos(3.0f * (absLat - PI / 3.0f));
    }

    // Rossby wave undulation
    float wave = 0.45f * std::sin(4.0f * sp.lon - 0.15f * time);
    vMeridional += wave * std::cos(sp.lat);

    // 3. Temperature T in advisor range [0.1, 10.0]
    float cosLat = std::cos(sp.lat);
    float T = 0.4f + 4.2f * (cosLat * cosLat) * std::exp(-1.4f * hNorm)
        + 0.25f * std::sin(sp.lon - 0.05f * time) * cosLat;
    T = std::clamp(T, 0.1f, 10.0f);

    // 4. Humidity q in advisor range [0.0, 0.1]
    float itcz = std::exp(-std::pow(sp.lat / 0.35f, 2.0f));
    float stormTrack = 0.6f * std::exp(-std::pow((absLat - 0.85f) / 0.25f, 2.0f));
    float q = 0.09f * std::clamp(itcz + stormTrack, 0.0f, 1.0f) * std::exp(-2.5f * hNorm);
    q = std::clamp(q, 0.0f, 0.1f);

    // Derive packed attributes: Humidity, CloudWater, LatentHeat, PhaseFlags
    float humidNorm = q / 0.1f;
    float cloudNorm = (humidNorm > 0.55f && hNorm > 0.15f && hNorm < 0.65f) ? (humidNorm - 0.55f) / 0.45f : 0.0f;
    float latentNorm = std::clamp(cloudNorm * std::max(0.0f, vVertical), 0.0f, 1.0f);
    uint8_t phaseFlags = 0;
    if (cloudNorm > 0.1f)  phaseFlags |= (1u << 0); // Bit 0: Condensation / Cloud
    if (cloudNorm > 0.65f) phaseFlags |= (1u << 1); // Bit 1: Precipitation

    // Convert spherical basis vectors (e_r, e_lat, e_lon) to Cartesian velocity
    float sinLat = std::sin(sp.lat);
    float cosLon = std::cos(sp.lon);
    float sinLon = std::sin(sp.lon);

    Vec3 e_r = { -cosLat * cosLon,  cosLat * sinLon, -sinLat };
    Vec3 e_lat = { sinLat * cosLon, -sinLat * sinLon, -cosLat };
    Vec3 e_lon = { sinLon,           cosLon,           0.0f };

    Vec3 vel = {
        vVertical * e_r.x + vMeridional * e_lat.x + vZonal * e_lon.x,
        vVertical * e_r.y + vMeridional * e_lat.y + vZonal * e_lon.y,
        vVertical * e_r.z + vMeridional * e_lat.z + vZonal * e_lon.z
    };

    return {
        sphericalToCartesian(sp.r, sp.lat, sp.lon),
        vel,
        T,
        q,
        packAttributes(humidNorm, cloudNorm, latentNorm, phaseFlags)
    };
}

static void initSyntheticParticles(std::vector<SyntheticParticle>& list, uint32_t count, float R, float H) {
    list.resize(count);
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> u01(0.0f, 1.0f);

    float rMin3 = R * R * R;
    float rMax3 = (R + H) * (R + H) * (R + H);

    for (uint32_t i = 0; i < count; ++i) {
        float r = std::cbrt(rMin3 + u01(rng) * (rMax3 - rMin3));
        float lat = std::asin(2.0f * u01(rng) - 1.0f);
        float lon = (2.0f * u01(rng) - 1.0f) * PI;
        list[i] = { r, lat, lon, static_cast<int>(i % 2) };
    }
}

static void advectParticles(std::vector<SyntheticParticle>& list, const std::vector<ClimateSample>& samples,
    float R, float H, float dt) {
    for (size_t i = 0; i < list.size(); ++i) {
        Vec3 nextPos = {
            samples[i].pos.x + samples[i].vel.x * dt,
            samples[i].pos.y + samples[i].vel.y * dt,
            samples[i].pos.z + samples[i].vel.z * dt
        };
        float r, lat, lon;
        cartesianToSpherical(nextPos, r, lat, lon);
        list[i].r = std::clamp(r, R + 0.25f, R + H - 0.25f);
        list[i].lat = std::clamp(lat, -PI * 0.495f, PI * 0.495f);
        list[i].lon = lon;
    }
}

static std::string formatFrameName(const std::string& ext, uint32_t frameIdx) {
    std::ostringstream oss;
    oss << "frame_" << std::setw(6) << std::setfill('0') << frameIdx << "." << ext;
    return oss.str();
}

static bool writeBinaryFrame(const fs::path& filepath, double timestamp, const std::vector<Particle>& particles) {
    std::ofstream ofs(filepath, std::ios::binary);
    if (!ofs) {
        std::cerr << "Error: Cannot write " << filepath << "\n";
        return false;
    }

    float minT = std::numeric_limits<float>::max();
    float maxT = std::numeric_limits<float>::lowest();
    for (const auto& p : particles) {
        minT = std::min(minT, p.temperature);
        maxT = std::max(maxT, p.temperature);
    }
    if (particles.empty()) {
        minT = 0.0f;
        maxT = 0.0f;
    }

    FrameHeader header{};
    header.version = 2;
    header.simulationTime = timestamp;
    header.particleCount = static_cast<uint32_t>(particles.size());
    header.gridCellCount = 0;
    header.minTemp = minT;
    header.maxTemp = maxT;

    ofs.write(reinterpret_cast<const char*>(&header), sizeof(FrameHeader));
    ofs.write(reinterpret_cast<const char*>(particles.data()), particles.size() * sizeof(Particle));
    return static_cast<bool>(ofs);
}

// =========================================================================
// Mode 1: Direct Synthetic .bin Generator (Fast for 1M / 5M / 10M datasets)
// =========================================================================

/**
 * @brief Generates synthetic atmospheric binary frames and recording metadata.
 *
 * Creates a synthetic particle simulation, evaluates the atmospheric
 * climate model for each frame, converts positions and velocities into
 * Vulkan coordinates, and writes binary frames compatible with the
 * application's Particle and FrameHeader structures.
 *
 * Also creates metadata.json containing particle information, frame
 * filenames, frame indices, timestamps, and simulation dimensions.
 *
 * @param outDir Directory where binary frames and metadata are written.
 * @param numParticles Number of particles in each frame.
 * @param numFrames Number of frames to generate.
 * @return 0 if generation succeeds; 1 if an error occurs.
 */
static int runGenerateBin(
    const fs::path& outDir,
    uint32_t numParticles,
    uint32_t numFrames)
{
    // The application needs at least three frames for its initial A/B/C buffers.
    if (numParticles == 0 || numFrames < 3) {
        std::cerr << "Error: At least one particle and three frames are required.\n";
        return 1;
    }

    fs::create_directories(outDir);

    constexpr float R = 30.0f;
    constexpr float H = 40.0f;
    constexpr float dt = 1.0f;

    std::vector<SyntheticParticle> state;
    initSyntheticParticles(state, numParticles, R, H);

    std::vector<ClimateSample> samples(numParticles);
    std::vector<Particle> gpuParticles(numParticles);

    // Store metadata for every generated frame.
    json frameMetadata = json::array();

    for (uint32_t f = 0; f < numFrames; ++f) {
        const float time = static_cast<float>(f) * dt;

        // Evaluate the atmospheric model for every particle.
        for (uint32_t i = 0; i < numParticles; ++i) {
            samples[i] = evaluateClimateField(
                state[i], R, H, time);

            const ClimateSample& sample = samples[i];
            Particle& particle = gpuParticles[i];

            // Convert simulation coordinates (x, y, z)
            // into Vulkan coordinates (x, -z, y).
            particle.position[0] = sample.pos.x;
            particle.position[1] = -sample.pos.z;
            particle.position[2] = sample.pos.y;

            particle.velocity[0] = sample.vel.x;
            particle.velocity[1] = -sample.vel.z;
            particle.velocity[2] = sample.vel.y;

            particle.temperature = sample.T;

            // Internal energy is not currently calculated by this model.
            particle.internalEnergy = 0.0f;

            particle.typeIndex =
                static_cast<uint32_t>(state[i].type);

            particle.packedAttributes = sample.packed;
        }

        // Generate the binary frame filename.
        const std::string filename = formatFrameName("bin", f);
        const fs::path outFile = outDir / filename;

        // Write the binary frame.
        if (!writeBinaryFrame(
            outFile,
            static_cast<double>(time),
            gpuParticles)) {
            return 1;
        }

        // Record metadata for this frame.
        frameMetadata.push_back({
            {"file", filename},
            {"frameIndex", f},
            {"simulationTime", static_cast<double>(time)},
            {"rotationAngle", 0.006283185 * static_cast<double>(time)}
            });

        std::cout
            << "[generate-bin] Wrote "
            << filename
            << " (" << fs::file_size(outFile) << " bytes)\n";

        // Advance particles for the next simulation frame.
        advectParticles(state, samples, R, H, dt);
    }

    // Create recording metadata.
    json metadata;

    metadata["version"] = 2;
    metadata["particleCount"] = numParticles;
    metadata["radius"] = R;
    metadata["height"] = H;
    metadata["coordinateSystem"] = "Vulkan (x, -z, y)";

    metadata["particleTypes"] = json::array({
        {
            {"index", 0},
            {"name", "Argon"},
            {"symbol", "Ar"}
        },
        {
            {"index", 1},
            {"name", "Neon"},
            {"symbol", "Ne"}
        }
        });

    metadata["frameCount"] = numFrames;
    metadata["frames"] = frameMetadata;

    // Write metadata.json.
    const fs::path metadataPath = outDir / "metadata.json";

    std::ofstream metadataFile(metadataPath);

    if (!metadataFile) {
        std::cerr
            << "Error: Cannot write metadata file: "
            << metadataPath << "\n";
        return 1;
    }

    metadataFile << metadata.dump(4) << '\n';

    if (!metadataFile) {
        std::cerr
            << "Error: Failed while writing metadata file: "
            << metadataPath << "\n";
        return 1;
    }

    std::cout
        << "\nSynthetic binary generation successful.\n"
        << "Particles per frame: " << numParticles << "\n"
        << "Frames generated: " << numFrames << "\n"
        << "Metadata: " << metadataPath.string() << "\n";

    return 0;
}


// =========================================================================
// Mode 2: Synthetic JSON Generator (Matches Advisor io.cpp Schema)
// =========================================================================
static int runGenerateJson(const fs::path& outDir, uint32_t numParticles, uint32_t numFrames) {
    fs::create_directories(outDir);
    const float R = 30.0f, H = 40.0f, dt = 1.0f;

    std::vector<SyntheticParticle> state;
    initSyntheticParticles(state, numParticles, R, H);
    std::vector<ClimateSample> samples(numParticles);

    for (uint32_t f = 0; f < numFrames; ++f) {
        float time = f * dt;
        for (uint32_t i = 0; i < numParticles; ++i) {
            samples[i] = evaluateClimateField(state[i], R, H, time);
        }

        fs::path outFile = outDir / formatFrameName("json", f);
        std::ofstream ofs(outFile);
        if (!ofs) {
            std::cerr << "Error: Cannot write " << outFile << "\n";
            return 1;
        }

        ofs << std::fixed << std::setprecision(6);
        ofs << "{\n";
        ofs << "  \"frame\": " << f << ",\n";
        ofs << "  \"time\": " << time << ",\n";
        ofs << "  \"rotation_angle\": " << (0.006283185f * time) << ",\n";
        ofs << "  \"R\": " << R << ",\n";
        ofs << "  \"H\": " << H << ",\n";
        ofs << "  \"N\": " << numParticles << ",\n";
        ofs << "  \"types\": [\n"
            << "    {\"name\": \"Argon\", \"symbol\": \"Ar\"},\n"
            << "    {\"name\": \"Neon\", \"symbol\": \"Ne\"}\n"
            << "  ],\n";
        ofs << "  \"particles\": [\n";
        for (uint32_t i = 0; i < numParticles; ++i) {
            ofs << "    {\"x\": " << samples[i].pos.x
                << ", \"y\": " << samples[i].pos.y
                << ", \"z\": " << samples[i].pos.z
                << ", \"type\": " << state[i].type
                << ", \"T\": " << samples[i].T
                << ", \"q\": " << samples[i].q << "}";
            if (i + 1 < numParticles) ofs << ",";
            ofs << "\n";
        }
        ofs << "  ]\n}\n";
        ofs.close();

        std::cout << "[generate-json] Wrote " << outFile.filename().string() << "\n";
        advectParticles(state, samples, R, H, dt);
    }
    return 0;
}

// =========================================================================
// Mode 3: JSON-to-.bin Preprocessor (Works on Advisor & Synthetic JSONs)
// Derives velocity via finite differences between consecutive frames
// =========================================================================
struct TypeDefinition {
    std::string name;
    std::string symbol;
};

struct RawJsonFrame {
    uint32_t frameIndex = 0;
    double time = 0.0;
    double rotationAngle = 0.0;
    double radius = 0.0;
    double height = 0.0;

    std::vector<TypeDefinition> types;
    std::vector<Particle> particles;
};

/**
 * @brief Loads and validates one JSON frame from disk.
 *
 * Reads frame metadata, particle type definitions, and particle data.
 * Converts each JSON particle into the binary Particle structure.
 *
 * @param filepath Path to the JSON frame file.
 * @param outFrame Receives the loaded frame data.
 * @param error Receives an error description if loading fails.
 * @return true if the frame was loaded successfully; false otherwise.
 */
static bool loadJsonFrame(
    const fs::path& filepath,
    RawJsonFrame& outFrame,
    std::string& error)
{
    try {
        std::ifstream ifs(filepath);

        if (!ifs) {
            error = "Cannot open JSON file: " + filepath.string();
            return false;
        }

        json data;
        ifs >> data;

        // Validate required top-level fields.
        const std::vector<std::string> requiredFields = {
            "frame", "time", "rotation_angle",
            "R", "H", "N", "types", "particles"
        };

        for (const auto& field : requiredFields) {
            if (!data.contains(field)) {
                error = "Missing JSON field '" + field +
                    "' in " + filepath.string();
                return false;
            }
        }

        // Read frame metadata.
        RawJsonFrame frame{};

        frame.frameIndex = data.at("frame").get<uint32_t>();
        frame.time = data.at("time").get<double>();
        frame.rotationAngle = data.at("rotation_angle").get<double>();
        frame.radius = data.at("R").get<double>();
        frame.height = data.at("H").get<double>();

        if (!std::isfinite(frame.time) ||
            !std::isfinite(frame.rotationAngle) ||
            !std::isfinite(frame.radius) ||
            !std::isfinite(frame.height)) {
            error = "Invalid non-finite frame metadata in " +
                filepath.string();
            return false;
        }

        // Read particle type definitions.
        const auto& typesJson = data.at("types");

        if (!typesJson.is_array() || typesJson.empty()) {
            error = "Invalid or empty types array in " +
                filepath.string();
            return false;
        }

        for (const auto& typeJson : typesJson) {
            if (!typeJson.contains("name") ||
                !typeJson.contains("symbol")) {
                error = "A particle type is missing name or symbol in " +
                    filepath.string();
                return false;
            }

            frame.types.push_back({
                typeJson.at("name").get<std::string>(),
                typeJson.at("symbol").get<std::string>()
                });
        }

        // Validate particle array and declared count.
        const auto& particlesJson = data.at("particles");

        if (!particlesJson.is_array()) {
            error = "Particles field is not an array in " +
                filepath.string();
            return false;
        }

        const uint32_t declaredCount = data.at("N").get<uint32_t>();

        if (particlesJson.size() != declaredCount) {
            error = "Particle count mismatch in " +
                filepath.string();
            return false;
        }

        if (declaredCount == 0) {
            error = "Frame contains no particles: " +
                filepath.string();
            return false;
        }

        frame.particles.reserve(declaredCount);

        // Convert JSON particles into the binary Particle format.
        for (const auto& particleJson : particlesJson) {
            const std::vector<std::string> particleFields = {
                "x", "y", "z", "type", "T", "q"
            };

            for (const auto& field : particleFields) {
                if (!particleJson.contains(field)) {
                    error = "Particle is missing field '" + field +
                        "' in " + filepath.string();
                    return false;
                }
            }

            const double x = particleJson.at("x").get<double>();
            const double y = particleJson.at("y").get<double>();
            const double z = particleJson.at("z").get<double>();
            const double temperature = particleJson.at("T").get<double>();
            const double internalEnergy = particleJson.at("q").get<double>();

            if (!std::isfinite(x) || !std::isfinite(y) ||
                !std::isfinite(z) || !std::isfinite(temperature) ||
                !std::isfinite(internalEnergy)) {
                error = "Particle contains a non-finite value in " +
                    filepath.string();
                return false;
            }

            const auto& typeJson = particleJson.at("type");

            if (!typeJson.is_number_integer()) {
                error = "Particle type index is not an integer in " +
                    filepath.string();
                return false;
            }

            const int64_t typeIndex = typeJson.get<int64_t>();

            if (typeIndex < 0 ||
                static_cast<uint64_t>(typeIndex) >= frame.types.size()) {
                error = "Particle type index is out of range in " +
                    filepath.string();
                return false;
            }

            // Ensure double values can safely fit into float fields.
            const double maxFloat =
                static_cast<double>(std::numeric_limits<float>::max());

            if (std::abs(x) > maxFloat ||
                std::abs(y) > maxFloat ||
                std::abs(z) > maxFloat ||
                std::abs(temperature) > maxFloat ||
                std::abs(internalEnergy) > maxFloat) {
                error = "Particle value exceeds float range in " +
                    filepath.string();
                return false;
            }

            Particle p{};

            //p.position[0] = static_cast<float>(x);
            //p.position[1] = static_cast<float>(y);
            //p.position[2] = static_cast<float>(z);

            // Convert simulation coordinates to Vulkan coordinates.
            p.position[0] = static_cast<float>(x);
            p.position[1] = static_cast<float>(-z);
            p.position[2] = static_cast<float>(y);

            p.temperature = static_cast<float>(temperature);
            p.internalEnergy = static_cast<float>(internalEnergy);

            p.velocity[0] = 0.0f;
            p.velocity[1] = 0.0f;
            p.velocity[2] = 0.0f;

            p.typeIndex = static_cast<uint32_t>(typeIndex);
            p.packedAttributes = 0;

            frame.particles.push_back(p);
        }

        outFrame = std::move(frame);
        return true;
    }
    catch (const std::exception& e) {
        error = "Failed to load " + filepath.string() +
            ": " + e.what();
        return false;
    }
}



/*
static bool loadJsonFrame(const fs::path& filepath, RawJsonFrame& out) {
    std::ifstream ifs(filepath);
    if (!ifs) return false;

    json doc;
    ifs >> doc;

    out.time = doc.value("time", 0.0);
    const auto& arr = doc.at("particles");
    out.particles.resize(arr.size());

    for (size_t i = 0; i < arr.size(); ++i) {
        const auto& p = arr[i];
        float q = p.value("q", 0.0f);
        float humidNorm = std::clamp(q / 0.1f, 0.0f, 1.0f);

        out.particles[i].position[0] = p.at("x").get<float>();
        out.particles[i].position[1] = p.at("y").get<float>();
        out.particles[i].position[2] = p.at("z").get<float>();
        out.particles[i].temperature = p.at("T").get<float>();
        out.particles[i].velocity[0] = 0.0f;
        out.particles[i].velocity[1] = 0.0f;
        out.particles[i].velocity[2] = 0.0f;
        out.particles[i].packedAttributes = packAttributes(humidNorm, 0.0f, 0.0f, 0);
    }
    return true;
}

static int runConvertJsonToBin(const fs::path& inDir, const fs::path& outDir) {
    fs::create_directories(outDir);

    std::vector<fs::path> jsonFiles;
    for (const auto& entry : fs::directory_iterator(inDir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            std::string name = entry.path().filename().string();
            if (name.rfind("frame_", 0) == 0) {
                jsonFiles.push_back(entry.path());
            }
        }
    }
    std::sort(jsonFiles.begin(), jsonFiles.end());

    if (jsonFiles.empty()) {
        std::cerr << "Error: No frame_*.json files found in " << inDir << "\n";
        return 1;
    }

    RawJsonFrame prev, curr;
    if (!loadJsonFrame(jsonFiles[0], curr)) {
        std::cerr << "Error: Failed to parse " << jsonFiles[0] << "\n";
        return 1;
    }

    for (size_t f = 0; f < jsonFiles.size(); ++f) {
        RawJsonFrame next;
        bool hasNext = (f + 1 < jsonFiles.size());
        if (hasNext && !loadJsonFrame(jsonFiles[f + 1], next)) {
            std::cerr << "Error: Failed to parse " << jsonFiles[f + 1] << "\n";
            return 1;
        }

        if (hasNext && next.particles.size() == curr.particles.size()) {
            float invDt = (next.time > curr.time) ? static_cast<float>(1.0 / (next.time - curr.time)) : 1.0f;
            for (size_t i = 0; i < curr.particles.size(); ++i) {
                curr.particles[i].velocity[0] = (next.particles[i].position[0] - curr.particles[i].position[0]) * invDt;
                curr.particles[i].velocity[1] = (next.particles[i].position[1] - curr.particles[i].position[1]) * invDt;
                curr.particles[i].velocity[2] = (next.particles[i].position[2] - curr.particles[i].position[2]) * invDt;
            }
        }
        else if (f > 0 && prev.particles.size() == curr.particles.size()) {
            float invDt = (curr.time > prev.time) ? static_cast<float>(1.0 / (curr.time - prev.time)) : 1.0f;
            for (size_t i = 0; i < curr.particles.size(); ++i) {
                curr.particles[i].velocity[0] = (curr.particles[i].position[0] - prev.particles[i].position[0]) * invDt;
                curr.particles[i].velocity[1] = (curr.particles[i].position[1] - prev.particles[i].position[1]) * invDt;
                curr.particles[i].velocity[2] = (curr.particles[i].position[2] - prev.particles[i].position[2]) * invDt;
            }
        }

        fs::path outFile = outDir / (jsonFiles[f].stem().string() + ".bin");
        if (!writeBinaryFrame(outFile, curr.time, curr.particles)) return 1;
        std::cout << "[convert] " << jsonFiles[f].filename().string()
            << " -> " << outFile.filename().string()
            << " (" << curr.particles.size() << " particles, "
            << fs::file_size(outFile) << " bytes)\n";

        prev = std::move(curr);
        curr = std::move(next);
    }
    return 0;
}
*/

// =========================================================================
// Mode 4: Per-Particle .dat -> Per-Frame .bin Transposer
// Input:  folder containing particle_00000.dat, particle_00001.dat, ...
// Output: frame_000000.bin, frame_000001.bin, ... (48B FrameHeader + 32B Particle)
// =========================================================================
static Particle parseDatRowToParticle(const std::string& line, double& outTime) {
    // Columns in particle_*.dat:
    // 0:step 1:time 2:x 3:y 4:z 5:height 6:lat 7:lon
    // 8:v_r 9:v_lat 10:v_lon 11:T_particle 12:E_pot 13:dE_carry
    // 14:T_target 15:Q_in 16:Q_out 17:Q_net 18:T_physical_mean 19:q_vapor
    std::istringstream iss(line);
    long long step = 0;
    double time = 0.0;
    float x = 0, y = 0, z = 0, height = 0, latDeg = 0, lonDeg = 0;
    float vr = 0, vlat = 0, vlon = 0, T = 0;
    float ePot = 0, dECarry = 0, tTarget = 0, qIn = 0, qOut = 0, qNet = 0, tMean = 0, qVapor = 0;

    iss >> step >> time >> x >> y >> z >> height >> latDeg >> lonDeg
        >> vr >> vlat >> vlon >> T >> ePot >> dECarry
        >> tTarget >> qIn >> qOut >> qNet >> tMean >> qVapor;

    outTime = time;

    // 1. Convert spherical velocity (v_r, v_lat, v_lon) to simulation Cartesian (vx, vy, vz)
    // Matches simulation.cpp convention: lat = asin(-z/r), lon = atan2(y, -x)
    const float degToRad = PI / 180.0f;
    float lat = latDeg * degToRad;
    float lon = lonDeg * degToRad;
    float cosLat = std::cos(lat), sinLat = std::sin(lat);
    float cosLon = std::cos(lon), sinLon = std::sin(lon);

    Vec3 e_r   = { -cosLat * cosLon,  cosLat * sinLon, -sinLat };
    Vec3 e_lat = {  sinLat * cosLon, -sinLat * sinLon, -cosLat };
    Vec3 e_lon = {  sinLon,           cosLon,           0.0f   };

    float vx = vr * e_r.x + vlat * e_lat.x + vlon * e_lon.x;
    float vy = vr * e_r.y + vlat * e_lat.y + vlon * e_lon.y;
    float vz = vr * e_r.z + vlat * e_lat.z + vlon * e_lon.z;

    // 2. Option A: Remap simulation space (R = 30, -Z = North)
    //    to Vulkan Earth space (R = 1, +Y = North) via (x, -z, y) * SCALE
    constexpr float SIM_RADIUS   = 30.0f;
    constexpr float EARTH_RADIUS = 1.0f;
    constexpr float SCALE        = EARTH_RADIUS / SIM_RADIUS;

    Particle p{};
    p.position[0] =  x * SCALE;
    p.position[1] = -z * SCALE;
    p.position[2] =  y * SCALE;
    p.temperature =  T;

    p.velocity[0] =  vx * SCALE;
    p.velocity[1] = -vz * SCALE;
    p.velocity[2] =  vy * SCALE;

    // 3. Pack q_vapor [0..0.1] into byte 0 and Q_net [-0.5..0.5] into byte 2
    uint32_t humidByte = static_cast<uint32_t>(std::clamp(qVapor / 0.1f, 0.0f, 1.0f) * 255.0f);
    uint32_t heatByte  = static_cast<uint32_t>(std::clamp((qNet + 0.5f), 0.0f, 1.0f) * 255.0f);
    uint32_t phaseByte = (qVapor > 0.005f) ? 1u : 0u;

    p.packedAttributes = (humidByte & 0xFFu)
                       | ((heatByte & 0xFFu) << 16u)
                       | ((phaseByte & 0xFFu) << 24u);
    return p;
}

static int runConvertDatToBin(const fs::path& inDir, const fs::path& outDir,
    uint32_t maxFrames = 0, uint32_t stride = 1,
    uint32_t framesPerBatch = 50) {
    fs::create_directories(outDir);

    // 1. Collect and sort all particle_*.dat files
    std::vector<fs::path> datFiles;
    for (const auto& entry : fs::directory_iterator(inDir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".dat") {
            std::string name = entry.path().filename().string();
            if (name.rfind("particle_", 0) == 0) {
                datFiles.push_back(entry.path());
            }
        }
    }
    std::sort(datFiles.begin(), datFiles.end());

    if (datFiles.empty()) {
        std::cerr << "Error: No particle_*.dat files found in " << inDir << "\n";
        return 1;
    }

    // 2. Count total data rows from the first particle file (skipping header line)
    uint32_t totalRows = 0;
    {
        std::ifstream ifs(datFiles[0]);
        std::string line;
        std::getline(ifs, line); // skip header
        while (std::getline(ifs, line)) {
            if (!line.empty()) totalRows++;
        }

    }

    uint32_t totalOutputFrames = (totalRows + stride - 1) / stride;
    if (maxFrames > 0 && maxFrames < totalOutputFrames) {
        totalOutputFrames = maxFrames;
    }

    const uint32_t numParticles = static_cast<uint32_t>(datFiles.size());
    std::cout << "[convert-dat] Found " << numParticles << " particles, "
        << totalRows << " timesteps -> exporting " << totalOutputFrames
        << " frames (stride=" << stride << ", batch=" << framesPerBatch << ")\n";

    // 3. Transpose in RAM-safe frame batches
    for (uint32_t batchStart = 0; batchStart < totalOutputFrames; batchStart += framesPerBatch) {
        uint32_t batchCount = std::min(framesPerBatch, totalOutputFrames - batchStart);

        std::vector<std::vector<Particle>> frameParticles(batchCount, std::vector<Particle>(numParticles));
        std::vector<double> frameTimes(batchCount, 0.0);
        std::vector<float> minTemps(batchCount,  1e30f);
        std::vector<float> maxTemps(batchCount, -1e30f);

        uint32_t firstRowNeeded = batchStart * stride;
        uint32_t lastRowNeeded  = (batchStart + batchCount - 1) * stride;

        for (uint32_t pIdx = 0; pIdx < numParticles; ++pIdx) {
            std::ifstream ifs(datFiles[pIdx]);
            if (!ifs) {
                std::cerr << "Error: Cannot open " << datFiles[pIdx] << "\n";
                return 1;
            }

            std::string line;
            std::getline(ifs, line); // skip header row

            uint32_t row = 0;
            while (row <= lastRowNeeded && std::getline(ifs, line)) {
                if (line.empty()) continue;

                if (row >= firstRowNeeded && ((row - firstRowNeeded) % stride == 0)) {
                    uint32_t localF = (row - firstRowNeeded) / stride;
                    double t = 0.0;
                    Particle p = parseDatRowToParticle(line, t);

                    frameParticles[localF][pIdx] = p;
                    if (pIdx == 0) frameTimes[localF] = t;
                    minTemps[localF] = std::min(minTemps[localF], p.temperature);
                    maxTemps[localF] = std::max(maxTemps[localF], p.temperature);
                }
                row++;
            }
        }

        // 4. Flush this batch of frames to disk
        for (uint32_t localF = 0; localF < batchCount; ++localF) {
            uint32_t globalF = batchStart + localF;
            fs::path outFile = outDir / formatFrameName("bin", globalF);

            std::ofstream ofs(outFile, std::ios::binary);
            if (!ofs) {
                std::cerr << "Error: Cannot write " << outFile << "\n";
                return 1;
            }

            FrameHeader header{};
            header.magicNumber = 0x434C494D;
            header.version = 2;
            header.simulationTime = frameTimes[localF];
            header.particleCount = numParticles;
            header.gridCellCount = 0;
            header.minTemp       = minTemps[localF];
            header.maxTemp       = maxTemps[localF];

            ofs.write(reinterpret_cast<const char*>(&header), sizeof(FrameHeader));
            ofs.write(reinterpret_cast<const char*>(frameParticles[localF].data()),
                      frameParticles[localF].size() * sizeof(Particle));

            std::cout << "[convert-dat] Wrote " << outFile.filename().string()
                      << " (t=" << frameTimes[localF] << ", " << fs::file_size(outFile) << " bytes)\n";
        }
    }

    return 0;
}
// =========================================================================
// Helper: Load and validate a single .bin frame
// =========================================================================
static bool loadBinaryFrame(const fs::path& binFile, FrameHeader& header, std::vector<Particle>& particles) {
    std::ifstream ifs(binFile, std::ios::binary | std::ios::ate);
    if (!ifs) {
        std::cerr << "Error: Cannot open " << binFile << "\n";
        return false;
    }

    const size_t fileSize = static_cast<size_t>(ifs.tellg());
    if (fileSize < sizeof(FrameHeader)) {
        std::cerr << "Error: File too small to contain FrameHeader (" << fileSize << " bytes).\n";
        return false;
    }

    ifs.seekg(0);
    ifs.read(reinterpret_cast<char*>(&header), sizeof(FrameHeader));

    if (header.magicNumber != 0x434C494D) { // "CLIM"
        std::cerr << "Error: Invalid magic number (0x" << std::hex << header.magicNumber
            << std::dec << "). Expected 0x434C494D.\n";
        return false;
    }

    if (header.version != 2) {
        std::cerr << "Error: Unsupported binary frame version: "
            << header.version << ". Expected version 2.\n";
        return false;
    }

    const size_t expectedSize = sizeof(FrameHeader) + static_cast<size_t>(header.particleCount) * sizeof(Particle);
    if (fileSize != expectedSize) {
        std::cerr << "Error: Size mismatch! File is " << fileSize
            << " bytes, expected " << expectedSize << " bytes.\n";
        return false;
    }

    particles.resize(header.particleCount);
    ifs.read(reinterpret_cast<char*>(particles.data()),
        particles.size() * sizeof(Particle));
    return static_cast<bool>(ifs);
}

// =========================================================================
// Mode 6: Export .bin -> .json (single file OR entire folder)
// Optional maxParticles limits JSON size so VS Code opens it easily
// =========================================================================
static bool exportSingleBinToJson(const fs::path& binFile, const fs::path& jsonFile, uint32_t maxParticles = 0) {
    FrameHeader header{};
    std::vector<Particle> particles;
    if (!loadBinaryFrame(binFile, header, particles)) return false;

    uint32_t count = header.particleCount;
    if (maxParticles > 0 && maxParticles < count) {
        count = maxParticles;
    }

    std::ofstream ofs(jsonFile);
    if (!ofs) {
        std::cerr << "Error: Cannot write " << jsonFile << "\n";
        return false;
    }

    ofs << std::fixed << std::setprecision(6);
    ofs << "{\n";
    ofs << "  \"source_file\": \"" << binFile.filename().string() << "\",\n";
    ofs << "  \"version\": " << header.version << ",\n";
    ofs << "  \"timestamp\": " << header.simulationTime << ",\n";
    ofs << "  \"total_particles\": " << header.particleCount << ",\n";
    ofs << "  \"exported_particles\": " << count << ",\n";
    ofs << "  \"min_temp\": " << header.minTemp << ",\n";
    ofs << "  \"max_temp\": " << header.maxTemp << ",\n";
    ofs << "  \"particles\": [\n";

    for (uint32_t i = 0; i < count; ++i) {
        const auto& p = particles[i];
        uint32_t humid = (p.packedAttributes >> 0)  & 0xFFu;
        uint32_t cloud = (p.packedAttributes >> 8)  & 0xFFu;
        uint32_t heat  = (p.packedAttributes >> 16) & 0xFFu;
        uint32_t phase = (p.packedAttributes >> 24) & 0xFFu;

        ofs << "    {\"id\": " << i
            << ", \"x\": " << p.position[0]
            << ", \"y\": " << p.position[1]
            << ", \"z\": " << p.position[2]
            << ", \"T\": " << p.temperature
            << ", \"vx\": " << p.velocity[0]
            << ", \"vy\": " << p.velocity[1]
            << ", \"vz\": " << p.velocity[2]
            << ", \"humidity_byte\": " << humid
            << ", \"cloud_byte\": " << cloud
            << ", \"heat_byte\": " << heat
            << ", \"phase\": " << phase << "}";
        if (i + 1 < count) ofs << ",";
        ofs << "\n";
    }

    ofs << "  ]\n}\n";
    std::cout << "[bin-to-json] " << binFile.filename().string()
        << " -> " << jsonFile.string()
        << " (" << count << "/" << header.particleCount << " particles)\n";
    return true;
}

static int runBinToJson(const fs::path& inPath, const fs::path& outPath, uint32_t maxParticles = 0) {
    if (fs::is_regular_file(inPath)) {
        if (outPath.has_parent_path()) fs::create_directories(outPath.parent_path());
        return exportSingleBinToJson(inPath, outPath, maxParticles) ? 0 : 1;
    }

    if (fs::is_directory(inPath)) {
        fs::create_directories(outPath);
        std::vector<fs::path> binFiles;
        for (const auto& entry : fs::directory_iterator(inPath)) {
            if (entry.is_regular_file() && entry.path().extension() == ".bin") {
                binFiles.push_back(entry.path());
            }
        }
        std::sort(binFiles.begin(), binFiles.end());

        if (binFiles.empty()) {
            std::cerr << "Error: No .bin files found in " << inPath << "\n";
            return 1;
        }

        for (const auto& f : binFiles) {
            fs::path outJson = outPath / (f.stem().string() + ".json");
            if (!exportSingleBinToJson(f, outJson, maxParticles)) return 1;
        }
        return 0;
    }

    std::cerr << "Error: Input path does not exist: " << inPath << "\n";
    return 1;
}

/**
 * @brief Calculates particle velocities in a target frame using finite differences.
 *
 * Uses the positions from two reference frames to calculate velocity.
 * The reference frames can represent a forward, central, or backward
 * finite difference, depending on which frames are supplied.
 *
 * @param targetFrame Frame whose particle velocities will be updated.
 * @param frameA Earlier reference frame.
 * @param frameB Later reference frame.
 * @param error Receives an error description if calculation fails.
 * @return true if all velocities were calculated successfully; false otherwise.
 */
static bool calculateFrameVelocities(
    RawJsonFrame& targetFrame,
    const RawJsonFrame& frameA,
    const RawJsonFrame& frameB,
    std::string& error)
{
    if (frameA.particles.size() != targetFrame.particles.size() ||
        frameB.particles.size() != targetFrame.particles.size()) {
        error = "Particle count mismatch during velocity calculation.";
        return false;
    }

    const double deltaTime = frameB.time - frameA.time;

    if (!std::isfinite(deltaTime) || deltaTime <= 0.0) {
        error = "Invalid time interval during velocity calculation.";
        return false;
    }

    const double maxFloat =
        static_cast<double>(std::numeric_limits<float>::max());

    for (size_t i = 0; i < targetFrame.particles.size(); ++i) {
        const Particle& a = frameA.particles[i];
        const Particle& b = frameB.particles[i];

        Particle& target = targetFrame.particles[i];

        for (int axis = 0; axis < 3; ++axis) {
            const double positionDifference =
                static_cast<double>(b.position[axis]) -
                static_cast<double>(a.position[axis]);

            const double velocity = positionDifference / deltaTime;

            if (!std::isfinite(velocity) ||
                std::abs(velocity) > maxFloat) {
                error = "Invalid velocity calculated for particle " +
                    std::to_string(i) + ".";
                return false;
            }

            target.velocity[axis] = static_cast<float>(velocity);
        }
    }

    return true;
}
/**
 * @brief Converts JSON simulation frames into binary frames using a sliding window.
 *
 * Loads at most three frames at a time, validates their metadata, calculates
 * particle velocities using forward, central, and backward finite differences,
 * and writes the resulting binary frames.
 *
 * @param inputDir Directory containing frame_*.json files.
 * @param outputDir Directory where binary frames and metadata will be written.
 * @return 0 if conversion succeeds; 1 if an error occurs.
 */
static int runConvertJsonToBin(
    const fs::path& inputDir,
    const fs::path& outputDir)
{
    // Validate input directory.
    if (!fs::exists(inputDir) || !fs::is_directory(inputDir)) {
        std::cerr << "Error: Invalid input directory: "
            << inputDir << "\n";
        return 1;
    }

    // Discover JSON frames.
    std::vector<fs::path> jsonFiles;

    for (const auto& entry : fs::directory_iterator(inputDir)) {
        if (!entry.is_regular_file()) {
            continue;
        }

        const std::string filename =
            entry.path().filename().string();

        if (filename.starts_with("frame_") &&
            entry.path().extension() == ".json") {
            jsonFiles.push_back(entry.path());
        }
    }

    std::sort(jsonFiles.begin(), jsonFiles.end());

    if (jsonFiles.size() < 2) {
        std::cerr << "Error: At least two JSON frames are required "
            << "to calculate velocities.\n";
        return 1;
    }

    fs::create_directories(outputDir);

    // Load the first two frames.
    RawJsonFrame olderFrame;
    RawJsonFrame currentFrame;
    std::string error;

    if (!loadJsonFrame(jsonFiles[0], olderFrame, error) ||
        !loadJsonFrame(jsonFiles[1], currentFrame, error)) {
        std::cerr << "Error: " << error << "\n";
        return 1;
    }

    // Preserve recording metadata without retaining another full frame.
    const size_t expectedParticleCount = olderFrame.particles.size();
    const std::vector<TypeDefinition> expectedTypes = olderFrame.types;
    const double expectedRadius = olderFrame.radius;
    const double expectedHeight = olderFrame.height;

    const uint32_t firstFrameIndex = olderFrame.frameIndex;
    const double firstTime = olderFrame.time;

    // Keep small per-frame metadata without retaining particle arrays.
    json frameMetadata = json::array();

    frameMetadata.push_back({
        {"file", jsonFiles[0].stem().string() + ".bin"},
        {"frameIndex", olderFrame.frameIndex},
        {"simulationTime", olderFrame.time},
        {"rotationAngle", olderFrame.rotationAngle}
        });

    frameMetadata.push_back({
        {"file", jsonFiles[1].stem().string() + ".bin"},
        {"frameIndex", currentFrame.frameIndex},
        {"simulationTime", currentFrame.time},
        {"rotationAngle", currentFrame.rotationAngle}
        });

    /**
     * Validate a newly loaded frame against the recording metadata
     * and the previously loaded frame.
     */
    auto validateFrame = [&](const RawJsonFrame& frame,
        const RawJsonFrame& previousFrame,
        const fs::path& filepath) -> bool
        {
            if (frame.particles.size() != expectedParticleCount) {
                error = "Particle count changed in " + filepath.string();
                return false;
            }

            if (frame.types.size() != expectedTypes.size()) {
                error = "Particle type count changed in " + filepath.string();
                return false;
            }

            for (size_t t = 0; t < expectedTypes.size(); ++t) {
                if (frame.types[t].name != expectedTypes[t].name ||
                    frame.types[t].symbol != expectedTypes[t].symbol) {
                    error = "Particle type definitions changed in " +
                        filepath.string();
                    return false;
                }
            }

            if (frame.radius != expectedRadius ||
                frame.height != expectedHeight) {
                error = "Simulation dimensions changed in " +
                    filepath.string();
                return false;
            }

            if (frame.frameIndex <= previousFrame.frameIndex) {
                error = "Frame indices are not strictly increasing in " +
                    filepath.string();
                return false;
            }

            if (frame.time <= previousFrame.time) {
                error = "Simulation times are not strictly increasing in " +
                    filepath.string();
                return false;
            }

            return true;
        };

    if (!validateFrame(currentFrame, olderFrame, jsonFiles[1])) {
        std::cerr << "Error: " << error << "\n";
        return 1;
    }

    // First frame: forward difference.
    if (!calculateFrameVelocities(
        olderFrame, olderFrame, currentFrame, error)) {
        std::cerr << "Error: " << error << "\n";
        return 1;
    }

    if (!writeBinaryFrame(
        outputDir / (jsonFiles[0].stem().string() + ".bin"),
        olderFrame.time,
        olderFrame.particles)) {
        return 1;
    }

    // Process the remaining frames.
    for (size_t i = 2; i < jsonFiles.size(); ++i) {
        RawJsonFrame nextFrame;

        if (!loadJsonFrame(jsonFiles[i], nextFrame, error)) {
            std::cerr << "Error: " << error << "\n";
            return 1;
        }

        if (!validateFrame(nextFrame, currentFrame, jsonFiles[i])) {
            std::cerr << "Error: " << error << "\n";
            return 1;
        }

        frameMetadata.push_back({
            {"file", jsonFiles[i].stem().string() + ".bin"},
            {"frameIndex", nextFrame.frameIndex},
            {"simulationTime", nextFrame.time},
            {"rotationAngle", nextFrame.rotationAngle}
        });

        const bool isLastFrame = (i == jsonFiles.size() - 1);

        // Calculate the current frame's velocity.
        // For middle frames this is a central difference.
        if (!calculateFrameVelocities(
            currentFrame, olderFrame, nextFrame, error)) {
            std::cerr << "Error: " << error << "\n";
            return 1;
        }

        if (!writeBinaryFrame(
            outputDir / (jsonFiles[i - 1].stem().string() + ".bin"),
            currentFrame.time,
            currentFrame.particles)) {
            return 1;
        }

        if (isLastFrame) {
            // Last frame: backward difference.
            if (!calculateFrameVelocities(
                nextFrame, currentFrame, nextFrame, error)) {
                std::cerr << "Error: " << error << "\n";
                return 1;
            }

            if (!writeBinaryFrame(
                outputDir / (jsonFiles[i].stem().string() + ".bin"),
                nextFrame.time,
                nextFrame.particles)) {
                return 1;
            }
        }

        // Advance the sliding window.
        olderFrame = std::move(currentFrame);
        currentFrame = std::move(nextFrame);
    }

    // Create recording metadata.
    json metadata;

    metadata["version"] = 2;
    metadata["particleCount"] = expectedParticleCount;
    metadata["radius"] = expectedRadius;
    metadata["height"] = expectedHeight;
    metadata["coordinateSystem"] = "Vulkan (x, -z, y)";

    metadata["particleTypes"] = json::array();

    for (size_t i = 0; i < expectedTypes.size(); ++i) {
        metadata["particleTypes"].push_back({
            {"index", i},
            {"name", expectedTypes[i].name},
            {"symbol", expectedTypes[i].symbol}
            });
    }

    metadata["frameCount"] = jsonFiles.size();
    metadata["frames"] = frameMetadata;

    // Write metadata.json.
    const fs::path metadataPath = outputDir / "metadata.json";

    std::ofstream metadataFile(metadataPath);

    if (!metadataFile) {
        std::cerr << "Error: Cannot write metadata file: "
            << metadataPath << "\n";
        return 1;
    }

    metadataFile << metadata.dump(4) << '\n';

    if (!metadataFile) {
        std::cerr << "Error: Failed while writing metadata file: "
            << metadataPath << "\n";
        return 1;
    }

    std::cout << "Conversion successful.\n"
        << "Frames converted: " << jsonFiles.size() << "\n"
        << "Particles per frame: " << expectedParticleCount << "\n"
        << "First frame: " << firstFrameIndex << "\n";

    return 0;
}

int main(int argc, char* argv[]) {
    auto printUsage = []() {
        std::cout << "Usage:\n"
            << "  ClimatePreprocessor generate-json <out_dir> <num_particles> <num_frames>\n"
            << "  ClimatePreprocessor generate-bin  <out_dir> <num_particles> <num_frames>\n"
            << "  ClimatePreprocessor convert       <in_json_dir> <out_bin_dir>\n"
            << "  ClimatePreprocessor convert-dat   <in_dat_dir> <out_bin_dir> [max_frames] [stride]\n";
        };

    if (argc < 4) {
        printUsage();
        return 1;
    }

    const std::string mode = argv[1];

    try {
        if (mode == "generate-bin" && argc == 5) {
            return runGenerateBin(
                argv[2],
                static_cast<uint32_t>(std::stoul(argv[3])),
                static_cast<uint32_t>(std::stoul(argv[4]))
            );
        }
        if (mode == "generate-json" && argc == 5) {
            return runGenerateJson(
                argv[2],
                static_cast<uint32_t>(std::stoul(argv[3])),
                static_cast<uint32_t>(std::stoul(argv[4]))
            );
        }
        if (mode == "convert" && argc == 4) {
            return runConvertJsonToBin(argv[2], argv[3]);
        }
        if (mode == "convert-dat" && argc >= 4 && argc <= 6) {
            uint32_t maxFrames = (argc >= 5) ? static_cast<uint32_t>(std::stoul(argv[4])) : 0;
            uint32_t stride = (argc >= 6) ? static_cast<uint32_t>(std::stoul(argv[5])) : 1;
            if (stride == 0) {
                std::cerr << "Error: stride must be at least 1.\n";
                return 1;
            }
            return runConvertDatToBin(argv[2], argv[3], maxFrames, stride);
        }
        if (mode == "bin-to-json" && (argc == 4 || argc == 5)) {
            uint32_t maxParticles = (argc == 5) ? static_cast<uint32_t>(std::stoul(argv[4])) : 0;
            return runBinToJson(argv[2], argv[3], maxParticles);
        }
    }
    catch (const std::exception& e) {
        std::cerr << "Error parsing numeric arguments: " << e.what() << "\n";
        printUsage();
        return 1;
    }

    std::cerr << "Invalid arguments.\n";
    printUsage();
    return 1;
}

