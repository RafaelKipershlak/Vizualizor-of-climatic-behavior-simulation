#include "drawingIn3D.h"
#include <iostream>
#include <vulkan/vulkan.h>
#include "VulkanSetup.h"
#include "VulkanBuffer.h"
#include <vector>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include "ComputeShaders.h"
#include "GraphicsPipeline.h"
#include "Vertex.h"
#include "Synchronization.h"
#include "VulkanSurface.h"
#include "Swapchain.h"
#include "FrameSync.h"
#include <GLFW/glfw3.h>
#include "DepthResources.h"
#include "Camera.h"
#include "Texture.h"
#include <cmath>
#include <algorithm>
#include "CoarseWaterConverter.h"
#include "MmapStreamer.h"
#include <cstring>
#include <stdexcept>
#include "ParticleFormat.h"
#include "UIManager.h"
#include <memory>
#include "FrameManager.h"
#include <array>
#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>
#include <exception>
#include <utility>
#include <nlohmann/json.hpp>
#include <limits>
#include "TemperatureHistogramCompute.h"
#include "WindSpeedHistogramCompute.h"
#include "HumidityHistogramCompute.h"

std::vector<EarthVertex> generateSphereVertices(
    uint32_t slices,
    uint32_t stacks,
    float radius)
{
    std::vector<EarthVertex> vertices;

    const float PI = 3.14159265359f;

    for (uint32_t i = 0; i <= stacks; i++)
    {
        float v = static_cast<float>(i) / static_cast<float>(stacks);
        float phi = PI * v; // Latitude angle

        for (uint32_t j = 0; j <= slices; j++)
        {
            float u = static_cast<float>(j) / static_cast<float>(slices);
            float theta = 2.0f * PI * u; // Longitude angle

            float nx = std::sin(phi) * std::cos(theta);
            float ny = std::cos(phi);
            float nz = std::sin(phi) * std::sin(theta);

            EarthVertex vertex{};

            vertex.pos[0] = radius * nx;
            vertex.pos[1] = radius * ny;
            vertex.pos[2] = radius * nz;

            vertex.normal[0] = nx;
            vertex.normal[1] = ny;
            vertex.normal[2] = nz;

            vertex.uv[0] = 1.0f -u;
            vertex.uv[1] = v;

            vertices.push_back(vertex);
        }
    }

    return vertices;
}

std::vector<uint32_t> generateSphereIndices(
    uint32_t slices,
    uint32_t stacks)
{
    std::vector<uint32_t> indices;

    for (uint32_t i = 0; i < stacks; i++)
    {
        for (uint32_t j = 0; j < slices; j++)
        {
            uint32_t topLeft = i * (slices + 1) + j;
            uint32_t bottomLeft = (i + 1) * (slices + 1) + j;

            uint32_t topRight = topLeft + 1;
            uint32_t bottomRight = bottomLeft + 1;

            // First triangle
            indices.push_back(topLeft);
            indices.push_back(bottomLeft);
            indices.push_back(topRight);

            // Second triangle
            indices.push_back(topRight);
            indices.push_back(bottomLeft);
            indices.push_back(bottomRight);
        }
    }

    return indices;
}
/*
std::vector<Particle> generateTestParticles(uint32_t count, float earthRadius)
{
    std::vector<Particle> particles;
    particles.reserve(count);

    const float PI = 3.14159265359f;
    const float goldenAngle = PI * (3.0f - std::sqrt(5.0f));

    for (uint32_t i = 0; i < count; i++)
    {
        // Evenly distribute points over a sphere (Fibonacci sphere)
        float y = 1.0f - (static_cast<float>(i) / static_cast<float>(count - 1)) * 2.0f;
        float rAtY = std::sqrt(std::max(0.0f, 1.0f - y * y));
        float theta = goldenAngle * static_cast<float>(i);

        // Place slightly above the Earth's surface
        float altitude = 0.04f + 0.08f * static_cast<float>(i % 10) / 10.0f;
        float r = earthRadius + altitude;

        Particle p{};
        p.position[0] = r * std::cos(theta) * rAtY;
        p.position[1] = r * y;
        p.position[2] = r * std::sin(theta) * rAtY;

        // Equator (~+35°C) to Poles (~-50°C)
        p.temperature = 35.0f - 85.0f * std::abs(y);

        p.velocity[0] = 0.0f;
        p.velocity[1] = 0.0f;
        p.velocity[2] = 0.0f;
        p.packedAttributes = 0;

        particles.push_back(p);
    }

    return particles;
}
    */

std::vector<Particle> loadParticlesFromBin(const std::string& filepath)
{
    std::ifstream file(filepath, std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open particle binary file: " + filepath);
    }

    FrameHeader header{};
    file.read(reinterpret_cast<char*>(&header), sizeof(FrameHeader));
    if (header.magicNumber != 0x434C494D) {
        throw std::runtime_error("Invalid .bin magic number in: " + filepath);
    }

    std::vector<Particle> particles(header.particleCount);
    file.read(reinterpret_cast<char*>(particles.data()),
              particles.size() * sizeof(Particle));

    std::cout << "Loaded " << particles.size() << " particles from " << filepath
              << " (T range: [" << header.minTemp << ", " << header.maxTemp << "])\n";
    return particles;
}

static int MAX_FRAMES_IN_FLIGHT = 2;

static VkDescriptorSetLayout createCameraDescriptorSetLayout(VkDevice device)
{
    std::array<VkDescriptorSetLayoutBinding, 2> layoutBindings{};

    // Binding 0: Camera Uniform Buffer (Vertex Shader)
    layoutBindings[0].binding            = 0;
    layoutBindings[0].descriptorType     = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    layoutBindings[0].descriptorCount    = 1;
    layoutBindings[0].stageFlags         = VK_SHADER_STAGE_VERTEX_BIT;
    layoutBindings[0].pImmutableSamplers = nullptr;

    // Binding 1: Earth Texture Sampler (Fragment Shader)
    layoutBindings[1].binding            = 1;
    layoutBindings[1].descriptorType     = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    layoutBindings[1].descriptorCount    = 1;
    layoutBindings[1].stageFlags         = VK_SHADER_STAGE_FRAGMENT_BIT;
    layoutBindings[1].pImmutableSamplers = nullptr;

    VkDescriptorSetLayoutCreateInfo cameraLayoutInfo{};
    cameraLayoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    cameraLayoutInfo.bindingCount = static_cast<uint32_t>(layoutBindings.size());
    cameraLayoutInfo.pBindings    = layoutBindings.data();

    VkDescriptorSetLayout cameraDescriptorSetLayout = VK_NULL_HANDLE;

    VkResult result = vkCreateDescriptorSetLayout(
        device,
        &cameraLayoutInfo,
        nullptr,
        &cameraDescriptorSetLayout
    );

    if (result != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create camera descriptor set layout!");
    }

    return cameraDescriptorSetLayout;
}

static GraphicsPipeline createParticlePipeline(
    VkDevice device,
    VkFormat colorFormat,
    VkExtent2D extend,
    VkFormat depthFormat,
    VkDescriptorSetLayout cameraDescriptorSetLayout)
{
    auto bindingDescription = ParticleVertexInput::getBindingDescription();
    std::vector<VkVertexInputBindingDescription> particleBindings = {
       bindingDescription
    };

    auto attributeDescriptions = ParticleVertexInput::getAttributeDescriptions();

    std::vector<VkVertexInputAttributeDescription> particleAttributes(
        attributeDescriptions.begin(),
        attributeDescriptions.end()
    );

    GraphicsPipelineConfig particleConfig{};
    particleConfig.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    particleConfig.depthWriteEnable = VK_FALSE; // Depth-tested against Earth, but particles don't block each other
    particleConfig.blendingEnable = VK_TRUE;    // Smooth alpha blending for soft circular dots
    particleConfig.pushConstantSize = sizeof(ParticlePushConstants);

    return GraphicsPipeline(
        device,
        colorFormat,
        extend,
        particleBindings,
        particleAttributes,
        "shaders/particle.vert.spv",
        "shaders/particle.frag.spv",
        depthFormat,
        cameraDescriptorSetLayout,
        particleConfig
    );
}

static GraphicsPipeline createEarthPipeline(
    VkDevice device,
    VkFormat colorFormat,
    VkExtent2D extend,
    VkFormat depthFormat,
    VkDescriptorSetLayout cameraDescriptorSetLayout)
{
    //Vertex binding description, this Tells Vulkan how our vertices are arranged in memory.
    std::vector<VkVertexInputBindingDescription> bindings = {
        EarthVertex::getBindingDescription()
    };

    //Vertex attribute description, Tells Vulkan which part of each vertex represents the position.
    auto earthAttrs = EarthVertex::getAttributeDescriptions();
    std::vector<VkVertexInputAttributeDescription> attributes(earthAttrs.begin(), earthAttrs.end());

    //std::vector<VkVertexInputAttributeDescription> attributes = { attribute };

    GraphicsPipelineConfig meshConfig{};

    meshConfig.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST; // means every three vertices form a triangle.
    meshConfig.depthWriteEnable = VK_TRUE; // means depth values are written.
    meshConfig.blendingEnable = VK_FALSE; // means blending is disabled.
    meshConfig.pushConstantSize = sizeof(PushConstants);

    return GraphicsPipeline(
        device,
        colorFormat,
        extend,
        bindings,
        attributes,
        "shaders/sphere.vert.spv",
        "shaders/sphere.frag.spv",
        depthFormat,
        cameraDescriptorSetLayout,
        meshConfig
    );
}

static void createCameraDescriptors(
    VkDevice device,
    VkDescriptorSetLayout cameraDescriptorSetLayout,
    const VulkanBuffer& cameraBuffer,
    const Texture& earthTexture,
    VkDescriptorPool& cameraDescriptorPool,
    VkDescriptorSet& cameraDescriptorSet)
{
    std::array<VkDescriptorPoolSize, 2> poolSizes{};

    poolSizes[0].type            = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[0].descriptorCount = 1;
    poolSizes[1].type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = 1;

    cameraDescriptorPool = VK_NULL_HANDLE;

    VkResult result = vkCreateDescriptorPool(
        device,
        &poolInfo,
        nullptr,
        &cameraDescriptorPool
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create camera descriptor pool!");

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = cameraDescriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &cameraDescriptorSetLayout;

    cameraDescriptorSet = VK_NULL_HANDLE;

    result = vkAllocateDescriptorSets(
        device,
        &allocInfo,
        &cameraDescriptorSet
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to allocate camera descriptor set!");

    VkDescriptorBufferInfo bufferInfo{};
    bufferInfo.buffer = cameraBuffer.getBuffer();
    bufferInfo.offset = 0;
    bufferInfo.range = sizeof(CameraUniform);

    VkDescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfo.imageView = earthTexture.getImageView();
    imageInfo.sampler = earthTexture.getSampler();

    std::array<VkWriteDescriptorSet, 2> descriptorWrites{};
    descriptorWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    descriptorWrites[0].dstSet = cameraDescriptorSet;
    descriptorWrites[0].dstBinding = 0;
    descriptorWrites[0].dstArrayElement = 0;
    descriptorWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    descriptorWrites[0].descriptorCount = 1;
    descriptorWrites[0].pBufferInfo = &bufferInfo;

    descriptorWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    descriptorWrites[1].dstSet = cameraDescriptorSet;
    descriptorWrites[1].dstBinding = 1;
    descriptorWrites[1].dstArrayElement = 0;
    descriptorWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    descriptorWrites[1].descriptorCount = 1;
    descriptorWrites[1].pImageInfo = &imageInfo;

    vkUpdateDescriptorSets(
        device,
        static_cast<uint32_t>(descriptorWrites.size()),
        descriptorWrites.data(),
        0,
        nullptr
    );
}

static void uploadInitialBuffers(
    VulkanSetup* vkSetup,
    const VulkanBuffer& vStagingBuffer,
    const VulkanBuffer& verticesBuffer,
    VkDeviceSize vBufferSize,
    const VulkanBuffer& iStagingBuffer,
    const VulkanBuffer& indicesBuffer,
    VkDeviceSize iBufferSize,
    const VulkanBuffer& pStagingBuffer,
    const VulkanBuffer& particleBuffer,
    VkDeviceSize pBufferSize)
{
    for (size_t i = 0; i < vkSetup->getCommandBuffersCount(); i++)
    {
        if (vkSetup->StartRecording(i))
        {
            VkBufferCopy reg{};
            reg.size = vBufferSize;
            reg.srcOffset = 0;
            reg.dstOffset = 0;

            vkCmdCopyBuffer(
                vkSetup->getCommandBuffer(i),
                vStagingBuffer.getBuffer(),
                verticesBuffer.getBuffer(),
                1,
                &reg
            );

            Sync::bufferBarrier(
                vkSetup->getCommandBuffer(i),
                verticesBuffer.getBuffer(),
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
                VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,
                0,
                vBufferSize
            );

            VkBufferCopy reg2{};
            reg2.size = iBufferSize;
            reg2.srcOffset = 0;
            reg2.dstOffset = 0;

            vkCmdCopyBuffer(
                vkSetup->getCommandBuffer(i),
                iStagingBuffer.getBuffer(),
                indicesBuffer.getBuffer(),
                1,
                &reg2
            );

            Sync::bufferBarrier(
                vkSetup->getCommandBuffer(i),
                indicesBuffer.getBuffer(),
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
                VK_ACCESS_2_INDEX_READ_BIT,
                0,
                iBufferSize
            );

            VkBufferCopy reg3{};
            reg3.size = pBufferSize;
            reg3.srcOffset = 0;
            reg3.dstOffset = 0;

            vkCmdCopyBuffer(
                vkSetup->getCommandBuffer(i),
                pStagingBuffer.getBuffer(),
                particleBuffer.getBuffer(),
                1,
                &reg3
            );

            Sync::bufferBarrier(
                vkSetup->getCommandBuffer(i),
                particleBuffer.getBuffer(),
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
                VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,
                0,
                pBufferSize
            );

            vkSetup->StopRecording(i);
            vkSetup->submitCommandBuffer(i);
        }
    }

    vkQueueWaitIdle(vkSetup->getGraphicsQueue());
}

static void uploadGeometryBuffers(
    VulkanSetup* vkSetup,
    const VulkanBuffer& vStagingBuffer,
    const VulkanBuffer& verticesBuffer,
    VkDeviceSize vBufferSize,
    const VulkanBuffer& iStagingBuffer,
    const VulkanBuffer& indicesBuffer,
    VkDeviceSize iBufferSize)
{
    for (size_t i = 0; i < vkSetup->getCommandBuffersCount(); i++)
    {
        if (vkSetup->StartRecording(i))
        {
            VkCommandBuffer commandBuffer =
                vkSetup->getCommandBuffer(i);

            // Copy Earth vertices
            VkBufferCopy vertexCopy{};
            vertexCopy.size = vBufferSize;

            vkCmdCopyBuffer(
                commandBuffer,
                vStagingBuffer.getBuffer(),
                verticesBuffer.getBuffer(),
                1,
                &vertexCopy
            );

            // Make vertex data available to the graphics pipeline
            Sync::bufferBarrier(
                commandBuffer,
                verticesBuffer.getBuffer(),
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
                VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,
                0,
                vBufferSize
            );

            // Copy Earth indices
            VkBufferCopy indexCopy{};
            indexCopy.size = iBufferSize;

            vkCmdCopyBuffer(
                commandBuffer,
                iStagingBuffer.getBuffer(),
                indicesBuffer.getBuffer(),
                1,
                &indexCopy
            );

            // Make index data available to the graphics pipeline
            Sync::bufferBarrier(
                commandBuffer,
                indicesBuffer.getBuffer(),
                VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                VK_ACCESS_2_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
                VK_ACCESS_2_INDEX_READ_BIT,
                0,
                iBufferSize
            );

            vkSetup->StopRecording(i);
            vkSetup->submitCommandBuffer(i);
        }
    }

    vkQueueWaitIdle(vkSetup->getGraphicsQueue());
}

/**
 * @brief Holds a validated particle frame and its owned particle data.
 *
 * The particle data remains valid independently of the memory-mapped file.
 */
struct LoadedFrame
{
    FrameHeader header{};
    std::unique_ptr<char[]> particleData;
    VkDeviceSize particleDataSize = 0;
};

/**
 * @brief Stores the metadata of one frame in a recording.
 */
struct RecordingFrameInfo {
    std::string file;
    uint32_t frameIndex = 0;
    double simulationTime = 0.0;
    double rotationAngle = 0.0;
};

/**
 * @brief Holds a loaded particle frame together with its recording metadata.
 */
struct QueuedFrame
{
    LoadedFrame loadedFrame;
    RecordingFrameInfo metadata;
};

/**
 * @brief Stores the metadata shared by all frames in a recording.
 */
struct RecordingMetadata {
    uint32_t version = 0;
    uint32_t particleCount = 0;

    float radius = 0.0f;
    float height = 0.0f;

    std::string coordinateSystem;

    std::vector<RecordingFrameInfo> frames;
};

/**
 * @brief Thread-safe queue for transferring loaded frames to the main thread.
 */
struct FrameLoadingQueue
{
    static constexpr size_t MAX_QUEUED_FRAMES = 2;

    std::queue<QueuedFrame> frames;

    std::mutex mutex;
    std::condition_variable condition;

    bool finished = false;
    bool stopRequested = false;
    std::exception_ptr loadingError = nullptr;
};

enum class FrameLoadStatus
{
    Ready,
    NotReady,
    Finished
};

/**
 * @brief Loads and validates the metadata of a particle recording.
 *
 * Reads metadata.json from the specified recording directory and
 * populates the recording metadata structure.
 *
 * @param recordingDirectory Directory containing metadata.json.
 * @param metadata Receives the loaded recording metadata.
 * @param error Receives an error description if loading fails.
 * @return true if the metadata was loaded and validated successfully;
 *         false otherwise.
 */
static bool loadRecordingMetadata(
    const std::filesystem::path& recordingDirectory,
    RecordingMetadata& metadata,
    std::string& error)
{
    const auto metadataPath = recordingDirectory / "metadata.json";

    std::ifstream file(metadataPath);

    if (!file.is_open()) {
        error = "Could not open metadata.json.";
        return false;
    }

    try {
        nlohmann::json jsonData;
        file >> jsonData;

        if (!jsonData.is_object()) {
            error = "Metadata root must be a JSON object.";
            return false;
        }

        if (!jsonData.contains("version") ||
            !jsonData.contains("particleCount") ||
            !jsonData.contains("radius") ||
            !jsonData.contains("height") ||
            !jsonData.contains("coordinateSystem") ||
            !jsonData.contains("frameCount") ||
            !jsonData.contains("frames")) {
            error = "Metadata is missing required fields.";
            return false;
        }

        if (jsonData["version"] != 2) {
            error = "Unsupported recording metadata version.";
            return false;
        }

        if (!jsonData["particleCount"].is_number_unsigned() ||
            !jsonData["radius"].is_number() ||
            !jsonData["height"].is_number() ||
            !jsonData["coordinateSystem"].is_string() ||
            !jsonData["frameCount"].is_number_unsigned() ||
            !jsonData["frames"].is_array()) {
            error = "Metadata contains fields with invalid types.";
            return false;
        }

        RecordingMetadata loaded{};

        loaded.version = jsonData["version"].get<uint32_t>();
        loaded.particleCount =
            jsonData["particleCount"].get<uint32_t>();

        loaded.radius = jsonData["radius"].get<float>();
        loaded.height = jsonData["height"].get<float>();

        loaded.coordinateSystem =
            jsonData["coordinateSystem"].get<std::string>();

        const uint32_t declaredFrameCount =
            jsonData["frameCount"].get<uint32_t>();

        if (loaded.particleCount == 0 ||
            !std::isfinite(loaded.radius) ||
            !std::isfinite(loaded.height) ||
            loaded.radius <= 0.0f ||
            loaded.height <= 0.0f) {
            error = "Invalid particle count, radius, or height.";
            return false;
        }

        if (loaded.coordinateSystem != "Vulkan (x, -z, y)") {
            error = "Unexpected recording coordinate system.";
            return false;
        }

        if (declaredFrameCount == 0 ||
            declaredFrameCount != jsonData["frames"].size()) {
            error = "Frame count does not match the frames array.";
            return false;
        }

        for (const auto& frameJson : jsonData["frames"]) {
            if (!frameJson.is_object() ||
                !frameJson.contains("file") ||
                !frameJson.contains("frameIndex") ||
                !frameJson.contains("simulationTime") ||
                !frameJson.contains("rotationAngle")) {
                error = "A frame entry is missing required fields.";
                return false;
            }

            if (!frameJson["file"].is_string() ||
                !frameJson["frameIndex"].is_number_unsigned() ||
                !frameJson["simulationTime"].is_number() ||
                !frameJson["rotationAngle"].is_number()) {
                error = "A frame entry contains invalid field types.";
                return false;
            }

            RecordingFrameInfo frame{};

            frame.file = frameJson["file"].get<std::string>();
            frame.frameIndex =
                frameJson["frameIndex"].get<uint32_t>();
            frame.simulationTime =
                frameJson["simulationTime"].get<double>();
            frame.rotationAngle =
                frameJson["rotationAngle"].get<double>();

            const std::filesystem::path framePath(frame.file);

            if (frame.file.empty() ||
                framePath.is_absolute() ||
                framePath.has_parent_path() ||
                !std::isfinite(frame.simulationTime) ||
                !std::isfinite(frame.rotationAngle)) {
                error = "Invalid frame filename or metadata values.";
                return false;
            }

            if (!loaded.frames.empty()) {
                const auto& previous = loaded.frames.back();

                if (frame.frameIndex <= previous.frameIndex ||
                    frame.simulationTime <= previous.simulationTime) {
                    error = "Frame indices and simulation times must increase.";
                    return false;
                }
            }

            loaded.frames.push_back(std::move(frame));
        }

        metadata = std::move(loaded);
        return true;
    }
    catch (const nlohmann::json::exception& e) {
        error = std::string("Invalid metadata JSON: ") + e.what();
        return false;
    }
    catch (const std::exception& e) {
        error = std::string("Failed to load recording metadata: ") + e.what();
        return false;
    }
}

static const char* mapAndValidateParticleFrame(
    MmapStreamer& particleStreamer,
    const char* filepath,
    FrameHeader& frameHeader,
    VkDeviceSize& particleDataSize)
{
    constexpr uint32_t FRAME_FILE_MAGIC = 0x434C494D; // "CLIM"
    constexpr uint32_t FRAME_FILE_VERSION = 2;

    if (!particleStreamer.open(filepath))
    {
        throw std::runtime_error("Failed to map particle frame!");
    }

    // First, make sure the file is large enough to contain its header.
    if (particleStreamer.size() < sizeof(FrameHeader))
    {
        throw std::runtime_error("Particle frame is too small!");
    }

    // Copy the header into a properly aligned local object.
    std::memcpy(
        &frameHeader,
        particleStreamer.data(),
        sizeof(FrameHeader)
    );

    // Validate the header.
    if (frameHeader.magicNumber != FRAME_FILE_MAGIC)
    {
        throw std::runtime_error("Invalid particle frame magic!");
    }

    if (frameHeader.version != FRAME_FILE_VERSION)
    {
        throw std::runtime_error("Unsupported particle frame version!");
    }

    if (frameHeader.particleCount == 0)
    {
        throw std::runtime_error("Particle frame contains no particles!");
    }

    // Calculate the expected particle payload size.
    particleDataSize =
        static_cast<VkDeviceSize>(frameHeader.particleCount) * sizeof(Particle);

    // The payload starts immediately after the 48-byte header.
    VkDeviceSize expectedFileSize =
        sizeof(FrameHeader) + particleDataSize;

    // Verify that the actual file size matches the header.
    if (particleStreamer.size() != expectedFileSize)
    {
        throw std::runtime_error(
            "Particle frame size does not match its header!"
        );
    }

    std::cout << "Particle frame timestamp: "
        << frameHeader.simulationTime << '\n';

    std::cout << "Particle count: "
        << frameHeader.particleCount << '\n';

    std::cout << "Particle data size: "
        << particleDataSize << " bytes\n";

    std::cout << "Total file size: "
        << expectedFileSize << " bytes\n";

    // Get the beginning of the particle payload.
    // Skip the 48-byte FrameHeader.
    return static_cast<const char*>(particleStreamer.data())
        + sizeof(FrameHeader);
}

/**
 * @brief Loads and validates a particle frame into independently owned memory.
 *
 * @param filepath Path to the particle frame file.
 * @return A LoadedFrame containing the validated header and particle data.
 * @throws std::runtime_error if mapping or frame validation fails.
 */
static LoadedFrame loadParticleFrame(const char* filepath)
{
    MmapStreamer streamer;

    LoadedFrame loadedFrame{};

    const char* mappedData = mapAndValidateParticleFrame(
        streamer,
        filepath,
        loadedFrame.header,
        loadedFrame.particleDataSize
    );

    const size_t byteCount = static_cast<size_t>(loadedFrame.particleDataSize);
    // Copy the payload before the memory mapping is closed.
    loadedFrame.particleData = std::make_unique<char[]>(byteCount);
    std::memcpy(
        loadedFrame.particleData.get(),
        mappedData,
        byteCount
    );
    return loadedFrame;
}


/**
 * @brief Loads a sequence of particle frames using recording metadata
 *        and places them in the shared queue.
 *
 * @param loadingQueue Thread-safe queue receiving the loaded frames.
 * @param recordingMetadata Metadata describing the recording's frames.
 * @param firstFrameIndex Index of the first metadata frame to load.
 * @param frameCount Number of consecutive frames to load.
 *
 * @throws No exceptions escape this function; loading errors are stored
 *         in loadingQueue.loadingError.
 */
static void frameLoadingWorker(
    FrameLoadingQueue& loadingQueue,
    const RecordingMetadata& recordingMetadata,
    uint32_t firstFrameIndex,
    uint32_t frameCount)
{
    try
    {
        for (uint32_t i = 0; i < frameCount; ++i)
        {
            {
                std::lock_guard<std::mutex> lock(loadingQueue.mutex);

                if (loadingQueue.stopRequested)
                    break;
            }

            uint32_t streamingIndex = firstFrameIndex + i;

            // Ensure the requested frame exists in the recording metadata.
            if (streamingIndex >= recordingMetadata.frames.size())
                throw std::runtime_error("Frame index exceeds recording metadata.");

            // Get the frame's filename from the recording metadata.
            const auto& frameMetadata =
                recordingMetadata.frames[streamingIndex];

            // Load and validate the frame.
            const std::string filepath =
                (std::filesystem::path("data") / frameMetadata.file).string();

            LoadedFrame loadedFrame =
                loadParticleFrame(filepath.c_str());

            // Transfer ownership of the frame into the shared queue.
            {
                std::unique_lock<std::mutex> lock(loadingQueue.mutex);

                // Wait until the queue has space or shutdown is requested.
                loadingQueue.condition.wait(lock, [&loadingQueue]()
                    {
                        return loadingQueue.stopRequested ||
                            loadingQueue.frames.size() < FrameLoadingQueue::MAX_QUEUED_FRAMES;
                    });

                // Stop without inserting another frame.
                if (loadingQueue.stopRequested)
                    break;

                QueuedFrame queuedFrame{};

                queuedFrame.loadedFrame = std::move(loadedFrame);
                queuedFrame.metadata = frameMetadata;

                loadingQueue.frames.push(std::move(queuedFrame));
            }

            // Notify the main thread that a frame is available.
            loadingQueue.condition.notify_one();
        }
    }
    catch (...)
    {
        std::lock_guard<std::mutex> lock(loadingQueue.mutex);

        loadingQueue.loadingError = std::current_exception();
    }

    // Indicate that this worker has finished, successfully or otherwise.
    {
        std::lock_guard<std::mutex> lock(loadingQueue.mutex);

        loadingQueue.finished = true;
    }

    loadingQueue.condition.notify_all();
}

/**
 * @brief Retrieves the next loaded frame from the thread-safe queue.
 *
 * Waits until a frame is available or the loader has finished.
 *
 * @param loadingQueue Queue containing loaded frames.
 * @param loadedFrame Receives the next available frame.
 * @return true if a frame was retrieved; false if loading finished.
 * @throws The exception captured by the loader if loading failed and
 *         no more queued frames remain.
 */
static bool getNextLoadedFrame(
    FrameLoadingQueue& loadingQueue,
    QueuedFrame& queuedFrame)
{
    std::unique_lock<std::mutex> lock(loadingQueue.mutex);

    // Wait until a frame is available or loading finishes.
    loadingQueue.condition.wait(lock, [&loadingQueue]()
        {
            return !loadingQueue.frames.empty() || loadingQueue.finished;
        });

    // No frames remain, and the worker has finished.
    if (loadingQueue.frames.empty())
    {
        if (loadingQueue.loadingError)
            std::rethrow_exception(loadingQueue.loadingError);

        return false;
    }

    // Transfer ownership of the next frame to the caller.
    queuedFrame = std::move(loadingQueue.frames.front());
    loadingQueue.frames.pop();

    // Release the lock before notifying the worker.
    lock.unlock();

    // Tell the worker that space is available in the queue.
    loadingQueue.condition.notify_one();

    return true;
}

/**
 * @brief Attempts to retrieve the next loaded frame without blocking.
 *
 * @param loadingQueue Queue shared between the loader and rendering threads.
 * @param loadedFrame Receives the next frame when one is available.
 *
 * @return Ready if a frame was retrieved,
 *         NotReady if the queue is currently empty but loading continues,
 *         Finished if loading has completed and no frames remain.
 *
 * @throws The exception stored by the loader if loading failed and
 *         no queued frames remain.
 */
static FrameLoadStatus tryGetNextLoadedFrame(
    FrameLoadingQueue& loadingQueue,
    QueuedFrame& queuedFrame)
{
    std::unique_lock<std::mutex> lock(loadingQueue.mutex);

    // No frame is currently available.
    if (loadingQueue.frames.empty())
    {
        // The loader may still produce more frames.
        if (!loadingQueue.finished)
            return FrameLoadStatus::NotReady;

        // Loading has finished and the queue is empty.
        if (loadingQueue.loadingError)
            std::rethrow_exception(loadingQueue.loadingError);

        return FrameLoadStatus::Finished;
    }

    // Transfer ownership of the next frame to the caller.
    queuedFrame = std::move(loadingQueue.frames.front());
    loadingQueue.frames.pop();

    // Release the lock before notifying the worker.
    lock.unlock();

    // Tell the worker that space is available in the queue.
    loadingQueue.condition.notify_one();

    return FrameLoadStatus::Ready;
}

/**
 * @brief Uploads particle data using either blocking or nonblocking slot acquisition.
 *
 * @param vkSetup Vulkan setup managing upload command buffers and fences.
 * @param slotIndex Index of the upload slot to use.
 * @param stagingBuffer Staging buffer associated with the selected slot.
 * @param destinationBuffer GPU buffer receiving the particle data.
 * @param particleData CPU source data.
 * @param particleDataSize Number of bytes to upload.
 * @param waitForSlot If true, wait for the slot; otherwise return immediately
 *                    if it is busy.
 *
 * @return VK_SUCCESS if the upload was submitted,
 *         VK_NOT_READY if a nonblocking slot acquisition finds a busy slot.
 *
 * @throws std::runtime_error if recording, copying, or submission fails.
 */
static VkResult uploadParticleDataToGpu(
    VulkanSetup* vkSetup,
    uint32_t slotIndex,
    VulkanBuffer& stagingBuffer,
    const VulkanBuffer& destinationBuffer,
    const char* particleData,
    VkDeviceSize particleDataSize,
    bool waitForSlot)
{
    VkResult result = VK_SUCCESS;

    auto tStart = std::chrono::steady_clock::now();

    if (waitForSlot)
    {
        if (!vkSetup->StartUploadRecording(slotIndex))
        {
            throw std::runtime_error(
                "Failed to start blocking upload recording!"
            );
        }
    }
    else
    {
        result = vkSetup->TryStartUploadRecording(slotIndex);

        if (result != VK_SUCCESS)
            return result;
    }

    // DELETE THESE 4 LINES — already called above!
    // Keep the rest of your existing function unchanged.
    // Attempt to start recording without waiting for the GPU.
    /*
    result = vkSetup->TryStartUploadRecording(slotIndex);

    if (result != VK_SUCCESS)
        return result;

    */

   // Test: clock the time of each of the operations to see the time that takes to perform the operation 
   
   auto t0 = std::chrono::steady_clock::now();

    if (!stagingBuffer.copyTo(particleData, particleDataSize))
        throw std::runtime_error(
            "Failed to copy particle data into staging buffer!"
        );

    auto t1 = std::chrono::steady_clock::now();

    VkCommandBuffer commandBuffer =
        vkSetup->getUploadCommandBuffer(slotIndex);

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = 0;
    copyRegion.dstOffset = 0;
    copyRegion.size = particleDataSize;

    // Wait for previous compute reads before overwriting the buffer.
    Sync::bufferBarrier(
        commandBuffer,
        destinationBuffer.getBuffer(),
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,
        0,
        particleDataSize
    );

    vkCmdCopyBuffer(
        commandBuffer,
        stagingBuffer.getBuffer(),
        destinationBuffer.getBuffer(),
        1,
        &copyRegion
    );

    // Make uploaded data available to subsequent compute operations.
    Sync::bufferBarrier(
        commandBuffer,
        destinationBuffer.getBuffer(),
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
        0,
        particleDataSize
    );

    if (!vkSetup->StopUploadRecording(slotIndex))
        throw std::runtime_error(
            "Failed to finish particle upload recording!"
        );

    auto t2 = std::chrono::steady_clock::now();

    if (!vkSetup->submitUploadCommandBuffer(slotIndex))
        throw std::runtime_error(
            "Failed to submit particle upload!"
        );
    
    auto t3 = std::chrono::steady_clock::now();

    auto ms = [](auto a, auto b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    std::cout << "[Upload Breakdown] bytes=" << particleDataSize
          << " | start=" << ms(tStart, t0)
          << " ms | copyTo=" << ms(t0, t1)
          << " ms | record=" << ms(t1, t2)
          << " ms | submit=" << ms(t2, t3) << " ms\n";

    std::cout << "Particle upload submitted using slot "
        << slotIndex << "!\n";

    return VK_SUCCESS;
}

/**
 * @brief Loads, validates, and uploads a particle frame to a GPU buffer.
 *
 * @param vkSetup Vulkan setup object managing upload resources.
 * @param slotIndex Upload slot to use for this operation.
 * @param stagingBuffer CPU-visible staging buffer for this slot.
 * @param destinationBuffer GPU buffer receiving the particle data.
 * @param frameIndex Index of the frame file to load.
 * @param expectedParticleCount Expected number of particles.
 * @return The validated frame header.
 * @throws std::runtime_error if loading, validation, or uploading fails.
 */
static FrameHeader uploadFrameToBuffer(
    VulkanSetup* vkSetup,
    uint32_t slotIndex,
    VulkanBuffer& stagingBuffer,
    VulkanBuffer& destinationBuffer,
    uint32_t frameIndex,
    uint32_t expectedParticleCount)
{
    char filepath[64];
    std::snprintf(filepath, sizeof(filepath), "data/frame_%06u.bin", frameIndex);

    MmapStreamer streamer;
    FrameHeader header{};
    VkDeviceSize particleDataSize = 0;

    const char* particleData = mapAndValidateParticleFrame(
        streamer, filepath, header, particleDataSize);

    if (header.particleCount != expectedParticleCount)
        throw std::runtime_error(
            "Particle count does not match the existing GPU buffers!");

    uploadParticleDataToGpu(
        vkSetup,
        slotIndex,
        stagingBuffer,
        destinationBuffer,
        particleData,
        particleDataSize,
        true);

    return header;
}

/**
 * @brief Restores the initial three particle frames to their GPU buffers.
 *
 * Uses the recording metadata to identify the initial frame indices.
 *
 * @param vkSetup Vulkan setup object managing upload resources.
 * @param stagingBuffer0 Staging buffer for upload slot 0.
 * @param stagingBuffer1 Staging buffer for upload slot 1.
 * @param bufferA GPU buffer receiving the first frame.
 * @param bufferB GPU buffer receiving the second frame.
 * @param bufferC GPU buffer receiving the third frame.
 * @param particleCount Expected number of particles in each frame.
 * @param metadata Recording metadata containing the initial frame indices.
 * @return Headers for the three restored frames.
 * @throws std::runtime_error if loading, validation, or uploading fails.
 */
static std::array<FrameHeader, 3> restoreInitialFrames(
    VulkanSetup* vkSetup,
    VulkanBuffer& stagingBuffer0,
    VulkanBuffer& stagingBuffer1,
    VulkanBuffer& bufferA,
    VulkanBuffer& bufferB,
    VulkanBuffer& bufferC,
    uint32_t particleCount,
    const RecordingMetadata& metadata)
{
    if (metadata.frames.size() < 3)
        throw std::runtime_error("At least three frames are required.");

    std::array<FrameHeader, 3> headers{};

    headers[0] = uploadFrameToBuffer(
        vkSetup, 0, stagingBuffer0, bufferA,
        metadata.frames[0].frameIndex, particleCount);

    headers[1] = uploadFrameToBuffer(
        vkSetup, 1, stagingBuffer1, bufferB,
        metadata.frames[1].frameIndex, particleCount);

    headers[2] = uploadFrameToBuffer(
        vkSetup, 0, stagingBuffer0, bufferC,
        metadata.frames[2].frameIndex, particleCount);

    return headers;
}

static void printOriginalCpuParticles(
    const Particle* originalParticles,
    uint32_t particleCount)
{
    std::cout << "\n=== Original CPU Particle ===\n";

    for (uint32_t i = 0; i < particleCount; i++)
    {
        std::cout << "Particle " << i << '\n';

        std::cout << "Position: "
            << originalParticles[i].position[0] << ", "
            << originalParticles[i].position[1] << ", "
            << originalParticles[i].position[2] << '\n';

        std::cout << "Temperature: "
            << originalParticles[i].temperature << '\n';

        std::cout << "Velocity: "
            << originalParticles[i].velocity[0] << ", "
            << originalParticles[i].velocity[1] << ", "
            << originalParticles[i].velocity[2] << '\n';

        std::cout << "Packed attributes: 0x"
            << std::hex << originalParticles[i].packedAttributes
            << std::dec << '\n';
    }
}


static void executeParticleInterpolationAndReadback(
    VulkanSetup* vkSetup,
    ComputeShaders& interpolationCompute,
    const VulkanBuffer& renderQueue,
    const VulkanBuffer& readbackBuffer,
    uint32_t particleCount,
    VkDeviceSize particleDataSize,
    float alpha)
{
    uint32_t groupX = particleCount / 64 + (particleCount % 64 != 0);

    if (!vkSetup->StartComputeRecording(0))
    {
        throw std::runtime_error(
            "Failed to start interpolation command buffer!"
        );
    }

    VkCommandBuffer cmd =
        vkSetup->getComputeCommandBuffer(0);

    // 1. Dispatch interpolation shader
    ComputePushConstants pushConstants{};
    pushConstants.alpha = alpha;
    pushConstants.particleCount = particleCount;

    interpolationCompute.recordDispatch(
        cmd,
        0,                  // Descriptor set: A -> B
        pushConstants,
        groupX
    );

    // 2. Make compute writes available to transfer reads
    Sync::bufferBarrier(
        cmd,
        renderQueue.getBuffer(),

        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,

        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT,

        0,
        particleDataSize
    );

    // 3. Copy interpolated particles to readback buffer
    VkBufferCopy copy{};
    copy.srcOffset = 0;
    copy.dstOffset = 0;
    copy.size = particleDataSize;

    vkCmdCopyBuffer(
        cmd,
        renderQueue.getBuffer(),
        readbackBuffer.getBuffer(),
        1,
        &copy
    );

    if (!vkSetup->StopComputeRecording(0))
    {
        throw std::runtime_error(
            "Failed to finish interpolation command buffer!"
        );
    }

    vkSetup->submitComputeCommandBuffer(0);

    // 4. Wait for compute and readback copy to finish
    VkResult result =
        vkQueueWaitIdle(vkSetup->getComputeQueue());

    if (result != VK_SUCCESS)
    {
        throw std::runtime_error(
            "Interpolation execution failed!"
        );
    }
}


static void executeParticleComputeAndReadback(
    VulkanSetup* vkSetup,
    ComputeShaders& particleCompute,
    const VulkanBuffer& bufferB,
    const VulkanBuffer& readbackBuffer,
    uint32_t particleCount,
    VkDeviceSize particleDataSize)
{
    uint32_t groupX = particleCount / 64 + (particleCount % 64 != 0);

    if (!vkSetup->StartComputeRecording(0))
    {
        throw std::runtime_error("Failed to start compute command buffer!");
    }

    VkCommandBuffer computeCommandBuffer = vkSetup->getComputeCommandBuffer(0);

    // 1. Execute compute shader
    particleCompute.recordDispatch(
        computeCommandBuffer,
        groupX
    );

    // 2. Synchronize compute writes with transfer reads
    Sync::bufferBarrier(
        computeCommandBuffer,
        bufferB.getBuffer(),

        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,

        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT,

        0,
        particleDataSize
    );

    // 3. Copy Buffer B into the readback buffer
    VkBufferCopy readbackCopy{};
    readbackCopy.srcOffset = 0;
    readbackCopy.dstOffset = 0;
    readbackCopy.size = particleDataSize;

    vkCmdCopyBuffer(
        computeCommandBuffer,
        bufferB.getBuffer(),
        readbackBuffer.getBuffer(),
        1,
        &readbackCopy
    );

    if (!vkSetup->StopComputeRecording(0))
    {
        throw std::runtime_error("Failed to finish compute command buffer!");
    }

    vkSetup->submitComputeCommandBuffer(0);

    VkResult computeResult = vkQueueWaitIdle(vkSetup->getComputeQueue());

    if (computeResult != VK_SUCCESS)
    {
        throw std::runtime_error("Compute execution failed!");
    }
}

static void verifyParticleComputeReadback(
    VkDevice device,
    const VulkanBuffer& readbackBuffer,
    const Particle* originalParticles,
    uint32_t particleCount)
{
    void* mappedReadback = readbackBuffer.getMappedPtr();

    if (mappedReadback == nullptr)
    {
        throw std::runtime_error("Readback buffer is not mapped!");
    }

    // Invalidate cached memory before CPU reads GPU-written data.
    VkMappedMemoryRange invalidateRange{};
    invalidateRange.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    invalidateRange.memory = readbackBuffer.getMemory();
    invalidateRange.offset = 0;
    invalidateRange.size = VK_WHOLE_SIZE;

    VkResult invalidateResult = vkInvalidateMappedMemoryRanges(
        device,
        1,
        &invalidateRange
    );

    if (invalidateResult != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to invalidate readback memory!");
    }

    // Interpret the memory as an array of particles.
    const Particle* particles_readback =
        static_cast<const Particle*>(mappedReadback);

    for (uint32_t i = 0; i < particleCount; i++)
    {
        std::cout << "\nParticle " << i << '\n';

        std::cout << "Position: "
            << particles_readback[i].position[0] << ", "
            << particles_readback[i].position[1] << ", "
            << particles_readback[i].position[2] << '\n';

        std::cout << "Temperature: "
            << particles_readback[i].temperature << '\n';

        std::cout << "Velocity: "
            << particles_readback[i].velocity[0] << ", "
            << particles_readback[i].velocity[1] << ", "
            << particles_readback[i].velocity[2] << '\n';

        std::cout << "Packed attributes: 0x"
            << std::hex << particles_readback[i].packedAttributes
            << std::dec << '\n';
    }

    std::cout << "\n=== Comparison ===\n";

    for (uint32_t i = 0; i < particleCount; i++)
    {
        bool identical =
            std::memcmp(
                &originalParticles[i],
                &particles_readback[i],
                sizeof(Particle)
            ) == 0;

        std::cout << "Particle " << i << ": "
            << (identical ? "IDENTICAL" : "DIFFERENT")
            << '\n';
    }
}

// Generates predictable particle positions relative to frame A.
static std::vector<Particle> createInterpolationTestParticles(
    const std::vector<Particle>& particlesA,
    float positionOffset,
    float temperatureOffset,
    float velocityOffset,
    uint32_t packedAttributes)
{
    std::vector<Particle> particlesB(particlesA.size());

    for (size_t i = 0; i < particlesA.size(); ++i)
    {
        Particle p{};

        // Slightly move the particle from its original position.
        p.position[0] = particlesA[i].position[0] + positionOffset;
        p.position[1] = particlesA[i].position[1] + positionOffset;
        p.position[2] = particlesA[i].position[2] + positionOffset;

        // Slightly change temperature.
        p.temperature = particlesA[i].temperature + temperatureOffset;

        // Slightly change velocity.
        p.velocity[0] = particlesA[i].velocity[0] + velocityOffset;
        p.velocity[1] = particlesA[i].velocity[1] + velocityOffset;
        p.velocity[2] = particlesA[i].velocity[2] + velocityOffset;

        p.packedAttributes = packedAttributes;

        particlesB[i] = p;
    }

    return particlesB;
}

static void testInterpolationAlpha(
    VulkanSetup* vkSetup,
    ComputeShaders& interpolationCompute,
    const VulkanBuffer& renderQueue,
    const VulkanBuffer& readbackBuffer,
    uint32_t particleCount,
    VkDeviceSize particleDataSize,
    const Particle* particlesA,
    const std::vector<Particle>& particlesB,
    float alpha)
{
    // Calculate expected CPU result
    std::vector<Particle> expectedParticles(particleCount);

    for (uint32_t i = 0; i < particleCount; ++i)
    {
        const Particle& a = particlesA[i];
        const Particle& b = particlesB[i];

        Particle expected{};

        for (int j = 0; j < 3; ++j)
        {
            expected.position[j] =
                a.position[j] +
                (b.position[j] - a.position[j]) * alpha;

            expected.velocity[j] =
                a.velocity[j] +
                (b.velocity[j] - a.velocity[j]) * alpha;
        }

        expected.temperature =
            a.temperature +
            (b.temperature - a.temperature) * alpha;

        expected.packedAttributes = a.packedAttributes;

        expectedParticles[i] = expected;
    }

    std::cout << "\n====================================\n";
    std::cout << "Testing interpolation alpha = " << alpha << "\n";
    std::cout << "====================================\n";

    // Execute GPU interpolation
    executeParticleInterpolationAndReadback(
        vkSetup,
        interpolationCompute,
        renderQueue,
        readbackBuffer,
        particleCount,
        particleDataSize,
        alpha
    );

    // Compare GPU output with expected CPU output
    verifyParticleComputeReadback(
        vkSetup->getDevice(), // Use your actual device getter if available
        readbackBuffer,
        expectedParticles.data(),
        particleCount
    );
}


static void recreateSwapchain(
    GLFWwindow* window,
    VkDevice device,
    VkPhysicalDevice physicalDevice,
    VulkanSurface& surface,
    VkExtent2D& extend,
    Swapchain& swapchain,
    std::unique_ptr<DepthResources>& depthResourses,
    VkRenderingAttachmentInfo& depthAttachment,
    bool& depthInitialized,
    Camera& camera,
    bool& framebufferResized)
{
    int fbW = 0, fbH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    while (fbW == 0 || fbH == 0)
    {
        glfwGetFramebufferSize(window, &fbW, &fbH);
        glfwWaitEvents();
    }

    vkDeviceWaitIdle(device);

    surface.refresh();
    extend = surface.getExtent();
    swapchain.recreate(surface, device);

    depthResourses = std::make_unique<DepthResources>(physicalDevice, device, extend);
    depthAttachment.imageView = depthResourses->getImageView();
    depthInitialized = false;

    camera.updateAspectRatio(extend.width, extend.height);
    framebufferResized = false;
}

static float calculateFrameAlpha(
    double simulationTime,
    double timestampA,
    double timestampB)
{
    if (timestampB <= timestampA)
        throw std::runtime_error("Invalid frame timestamps.");

    double alpha =
        (simulationTime - static_cast<double>(timestampA)) /
        static_cast<double>(timestampB - timestampA);

    return static_cast<float>(std::clamp(alpha, 0.0, 1.0));
}


/**
 * @brief Updates playback time, interpolation alpha, UI, and camera reset state.
 *
 * @param lastTime      Previous wall-clock time.
 * @param fps           Smoothed frames-per-second value.
 * @param uiState       Current UI and playback state.
 * @param ui            UI manager used to draw the interface.
 * @param camera        Camera that can be reset by the UI.
 * @param extend        Current framebuffer dimensions.
 * @param frameManager  Metadata manager for the active interpolation pair.
 */
static void updatePlaybackAndUI(
    double& lastTime,
    float& fps,
    UIState& uiState,
    UIManager& ui,
    Camera& camera,
    VkExtent2D extend,
    FrameManager& frameManager)
{
    double now = glfwGetTime();

    float deltaTime = static_cast<float>(now - lastTime);
    lastTime = now;

    if (deltaTime > 0.0f)
        fps = 0.9f * fps + 0.1f * (1.0f / deltaTime);

    if (uiState.isPlaying)
    {
        const auto& firstFrame = frameManager.getFirstFrame();
        const auto& secondFrame = frameManager.getSecondFrame();

        const double frameIndexDelta =
            static_cast<double>(secondFrame.frameIndex) -
            static_cast<double>(firstFrame.frameIndex);

        const double timestampDelta =
            secondFrame.timestamp - firstFrame.timestamp;

        if (frameIndexDelta <= 0.0 ||
            timestampDelta <= 0.0 ||
            uiState.secondsPerFrame <= 0.0f)
        {
            throw std::runtime_error("Invalid playback timing configuration.");
        }

        const double simulationUnitsPerSecond =
            timestampDelta /
            (frameIndexDelta * static_cast<double>(uiState.secondsPerFrame));

        uiState.simulationTime +=
            static_cast<double>(deltaTime) *
            simulationUnitsPerSecond *
            static_cast<double>(uiState.playbackSpeed);
    }

    // Calculate alpha using the currently active frame pair.
    uiState.alpha = frameManager.getAlpha(uiState.simulationTime);

    ui.drawUI(uiState, fps);

    if (uiState.requestResetView)
    {
        camera = Camera(extend.width, extend.height);
        uiState.requestResetView = false;
    }
}


static bool acquireNextSwapchainImage(
    VkDevice device,
    Swapchain& swapchain,
    FrameSync& frameSync,
    int currentFrame,
    uint32_t& imageIndex,
    VkFence& currentFence)
{
    //wait for the current frame previos rendering and presentation to finish
    currentFence = frameSync.getInFlightFence(currentFrame);
    vkWaitForFences(
        device,
        1,
        &currentFence,
        VK_TRUE,
        UINT64_MAX
    );

    // get the next avilable image in the swapchain
    VkResult result = vkAcquireNextImageKHR(
        device,
        swapchain.getSwapchain(),
        UINT64_MAX,
        frameSync.getImageAvailable(currentFrame),
        VK_NULL_HANDLE,
        &imageIndex
    );

    if (result == VK_ERROR_OUT_OF_DATE_KHR)
    {
        return false;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
    {
        throw std::runtime_error("Failed to acquire swapchain image!");
    }

    // kAcquireNextImageKHR only checks whether the windowing system's presentation engine is done displaying the image,
    // and has released it back to the swapchain.
    // It does not check whether your own GPU has finished executing the rendering commands you previously submitted to that image.
    // SO WE CHECK if the GPU has finished rendring to that image
    VkFence fence = frameSync.getImagesInFlight(imageIndex);
    if (fence != VK_NULL_HANDLE)
    {
        vkWaitForFences(
            device,
            1,
            &fence,
            VK_TRUE,
            UINT64_MAX
        );
    }

    // link the current image to the current frame
    frameSync.setImagesInFlight(imageIndex, currentFrame);

    vkResetFences(device, 1, &currentFence);

    return true;
}

static void processCameraInputAndUpdateBuffer(
    GLFWwindow* window,
    UIManager& ui,
    UIState& uiState,
    Camera& camera,
    VulkanBuffer& cameraBuffer)
{
    //angleX += 0.01f;
    //angleY += 0.01f;

    if (!ui.wantsMouse())
    {
        const bool leftMousePressed =
            glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;

        const bool rightMousePressed =
            glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;

        if (leftMousePressed || rightMousePressed)
        {
            double mouseX, mouseY;
            glfwGetCursorPos(window, &mouseX, &mouseY);

            if (leftMousePressed)
            {
                // Existing behavior: left-click rotates the camera.
                camera.updateCameraYaw(mouseX, mouseY);
            }
            else
            {
                // New behavior: right-click pans the camera.
                camera.updateCameraPan(mouseX, mouseY);
            }
        }
        else
        {
            camera.setFirstMouse(true);
        }
    }
    else
    {
        camera.setFirstMouse(true);
    }

    if (!ui.wantsKeyboard())
    {
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS)
        {
            camera.updateHorizontalPosition(0.1f);
        }

        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS)
        {
            camera.updateHorizontalPosition(-0.1f);
        }

        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS)
        {
            camera.updateVerticalPosition(0.1f); // move forward
        }

        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS)
        {
            camera.updateVerticalPosition(-0.1f); // move backwards
        }
    }

    constexpr float zoomStep = 0.5f;

    if (uiState.requestZoomIn)
    {
        camera.updateZoom(zoomStep);
        uiState.requestZoomIn = false;
    }

    if (uiState.requestZoomOut)
    {
        camera.updateZoom(-zoomStep);
        uiState.requestZoomOut = false;
    }

    // Update the camera's yaw and pitch based on mouse movement
    // They recalculate the sine/cosine values that camera.getViewMatrix() uses
    camera.updateCameraYaw();
    camera.updateCameraPitch();

    // Gets the latest projection and view matrices from your camera. 
    // And Copies both matrices into the uniform buffer. we do that after input processing b
    // because we want the matrices to reflect the camera's latest position and orientation for this frame.
    CameraUniform cameraUniform{
        camera.getProjectionMatrix(),
        camera.getViewMatrix()
    };

    cameraBuffer.copyTo(&cameraUniform, sizeof(CameraUniform));
}

static void recordAndSubmitFrame(
    VulkanSetup* vkSetup,
    Swapchain& swapchain,
    FrameSync& frameSync,
    VkExtent2D extend,
    DepthResources& depthResourses,
    const VkRenderingAttachmentInfo& depthAttachment,
    bool& depthInitialized,
    GraphicsPipeline& pipeline,
    GraphicsPipeline& particlePipeline,
    VkDescriptorSet cameraDescriptorSet,
    const VulkanBuffer& verticesBuffer,
    const VulkanBuffer& indicesBuffer,
    uint32_t indexCount,
    const Camera::Mat4& model,
    float renderScale,
    int colorMapMode,
    float colorMapMinValue,
    float colorMapMaxValue,
    ComputeShaders& particleInterpolationCompute,
    const VulkanBuffer& renderQueue,
    uint32_t particleCount,
    float alpha,
    uint32_t activePairIndex,
    UIManager& ui,
    int currentFrame,
    uint32_t imageIndex,
    VkFence currentFence,
    VulkanBuffer & indirectDrawBuffer,
    const Camera::FrustumPlanes& frustumPlanes)
{
    //==========================================================
    // Check the Index
    //==========================================================
    if (activePairIndex >= 3)
    {
        throw std::runtime_error("Invalid interpolation descriptor set index.");
    }

    //==========================================================
    // building image memory barrier
    //==========================================================

    const auto& swapchainImages = swapchain.getSwapchainImages();
    auto& swapchainImageLayouts = swapchain.getSwapchainImageLayouts();
    const auto& swapchainImageViews = swapchain.getSwapchainImageViews();

    // create a renering color attachment
    VkRenderingAttachmentInfo colorAttachment{};
    colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;

    colorAttachment.imageView = swapchainImageViews[imageIndex];
    colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE; // store the rendered image so it can be presented

    colorAttachment.clearValue.color = { { 0.0005f, 0.0009f, 0.002f, 1.0f } };

    VkRenderingInfo renderingInfo{};
    renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;

    renderingInfo.renderArea.offset = { 0, 0 };
    renderingInfo.renderArea.extent = extend;

    renderingInfo.layerCount = 1;

    renderingInfo.colorAttachmentCount = 1;
    renderingInfo.pColorAttachments = &colorAttachment;

    renderingInfo.pDepthAttachment = &depthAttachment;

    if (const auto* prevCmd = static_cast<const VkDrawIndirectCommand*>(indirectDrawBuffer.getMappedPtr()))
{
    static uint32_t frameLogCounter = 0;
    if ((frameLogCounter++ % 60) == 0)
    {
        std::cout << "Indirect cmd = { v:" << prevCmd->vertexCount
          << ", i:" << prevCmd->instanceCount
          << ", fv:" << prevCmd->firstVertex
          << ", fi:" << prevCmd->firstInstance
          << " } / " << particleCount << '\n';
    }
}

    // Reset the indirect draw command on the CPU before recording this frame.
    // The compute shader atomically increments vertexCount for each particle
    // that passes frustum culling, and vkCmdDrawIndirect reads the final count.
    // Safe to write directly here because acquireNextSwapchainImage() already
    // waited on the frame fence (with MAX_FRAMES_IN_FLIGHT == 1). If
    // MAX_FRAMES_IN_FLIGHT is increased later, use one indirect buffer per frame
    // or reset it on the GPU via vkCmdUpdateBuffer.
    VkDrawIndirectCommand resetCmd{};
    resetCmd.vertexCount   = 0;     // Populated by compute shader atomicAdd
    resetCmd.instanceCount = 1;     // Draw one instance of the visible particle buffer
    resetCmd.firstVertex   = 0;     // Start at index 0 of renderQueue
    resetCmd.firstInstance = 0;
    indirectDrawBuffer.copyTo(&resetCmd, sizeof(VkDrawIndirectCommand));

    // render the image
    if (!vkSetup->StartRecording(currentFrame))
        throw std::runtime_error("Failed to start frame command buffer recording!");

    // Record commands...
        VkCommandBuffer commandBuffer = vkSetup->getCommandBuffer(currentFrame);

        // --------------------------------------------------
        // 1. Prepare interpolated particle data
        // --------------------------------------------------

        // previos graphics vertex reads must finish before the compute shaders overwrites renderQueue
        // meanig before updating the render buffer, we have to make sure the previos computation of of the buffer are finished
        // this protects the output buffer from being overwritten while the previous graphics frame is still reading it.

        Sync::bufferBarrier(
            commandBuffer,
            renderQueue.getBuffer(),

            VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
            VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,

            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_WRITE_BIT,

            0,
            renderQueue.getSize()
        );

        // Calculate the number of compute workgroups.
        // Our shader uses local_size_x = 64.
        uint32_t groupX = particleCount / 64 + (particleCount % 64 != 0);

        ComputePushConstants computeConstants{};
        computeConstants.frustumPlanes = frustumPlanes;
        computeConstants.alpha = alpha;
        computeConstants.particleCount = particleCount;
        computeConstants.renderScale = renderScale;

        
        // Select the interpolation descriptor set according to activePairIndex.
        particleInterpolationCompute.recordDispatch(
            commandBuffer,
            activePairIndex,
            computeConstants,
            groupX
        );

       
        // Compute atomicAdd writes must finish before vkCmdDrawIndirect reads vertexCount
        Sync::bufferBarrier(
            commandBuffer,
            indirectDrawBuffer.getBuffer(),
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
            VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
            0,
            sizeof(VkDrawIndirectCommand)
        );
        // Compute writes must be visible to vertex input reads.
        Sync::bufferBarrier(
            commandBuffer,
            renderQueue.getBuffer(),

            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_WRITE_BIT,

            VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
            VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,

            0,
            renderQueue.getSize()
        );

        // start drawing / rendering

        Sync::imageMemoryBarrier(
            commandBuffer,
            swapchainImages[imageIndex],

            swapchainImageLayouts[imageIndex],
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,

            VK_PIPELINE_STAGE_2_NONE,
            VK_ACCESS_2_NONE,

            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
        );

        swapchainImageLayouts[imageIndex] = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        // transfare the depth image layout and use
        if (!depthInitialized)
        {
            depthResourses.transitionLayout(commandBuffer);
            depthInitialized = true;
        }

        // Begin rendering
        vkCmdBeginRendering(commandBuffer, &renderingInfo);

        VkViewport viewport{};
        viewport.x        = 0.0f;
        viewport.y        = 0.0f;
        viewport.width    = static_cast<float>(extend.width);
        viewport.height   = static_cast<float>(extend.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.offset = { 0, 0 };
        scissor.extent = extend;
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

        // Tell Vulkan which graphics pipeline to use for subsequent draw commands.
        pipeline.bind(commandBuffer);

        // our shaders expext layout(set = 0, binding = 0) uniform CameraData
        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipeline.getPipelineLayout(),
            0,                          // First descriptor set
            1,                          // Number of descriptor sets
            &cameraDescriptorSet,
            0,                          // Dynamic offset count
            nullptr
        );

        //Tell Vulkan where to retrieve vertex data.
        VkBuffer vertexBufferHandle = verticesBuffer.getBuffer();
        VkDeviceSize vertexOffset = 0;
        vkCmdBindVertexBuffers(
            commandBuffer,
            0,
            1,
            &vertexBufferHandle,
            &vertexOffset // pointer to the buffer offset
        );

        // tell Vulkan that our indices are 32-bit unsigned integers.
        vkCmdBindIndexBuffer(
            commandBuffer,
            indicesBuffer.getBuffer(),
            0,
            VK_INDEX_TYPE_UINT32
        );

        // 2. Initialize the struct using proper C++ curly braces {}
        PushConstants pushConstants = {
            model
        };

        vkCmdPushConstants(
            commandBuffer,
            pipeline.getPipelineLayout(),
            VK_SHADER_STAGE_VERTEX_BIT,
            0,
            sizeof(PushConstants),
            &pushConstants
        );

        // Draw
        vkCmdDrawIndexed(
            commandBuffer,
            indexCount, // Number of indices to read
            1,          // Draw one cube
            0,          // Start at index 0
            0,          // No vertex offset
            0           // Start at instance 0
        );

        // --- Draw Climate Particles ---
        particlePipeline.bind(commandBuffer);

        // Pass the shared render scale to the particle vertex shader.
        ParticlePushConstants particlePushConstants{};

        particlePushConstants.renderScale = renderScale;
        particlePushConstants.colorMapMode = static_cast<uint32_t>(colorMapMode);
        particlePushConstants.minValue = colorMapMinValue;
        particlePushConstants.maxValue = colorMapMaxValue;

        vkCmdPushConstants(
            commandBuffer,
            particlePipeline.getPipelineLayout(),
            VK_SHADER_STAGE_VERTEX_BIT,
            0,
            sizeof(ParticlePushConstants),
            &particlePushConstants
        );

        vkCmdBindDescriptorSets(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            particlePipeline.getPipelineLayout(),
            0,
            1,
            &cameraDescriptorSet,
            0,
            nullptr
        );

        VkBuffer particleBufferHandle = renderQueue.getBuffer();
        VkDeviceSize particleOffset = 0;
        vkCmdBindVertexBuffers(
            commandBuffer,
            0,
            1,
            &particleBufferHandle,
            &particleOffset
        );
        
        vkCmdDrawIndirect(
            commandBuffer,
            indirectDrawBuffer.getBuffer(),
            0, // offset
            1, // drawCount
            sizeof(VkDrawIndirectCommand)
        );
        
        
        
        ui.render(commandBuffer);

        // End rendering
        vkCmdEndRendering(commandBuffer);

        // transfare image to present mode
        Sync::imageMemoryBarrier(
            commandBuffer,
            swapchainImages[imageIndex],

            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,

            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,

            VK_PIPELINE_STAGE_2_NONE,
            VK_ACCESS_2_NONE
        );

        swapchainImageLayouts[imageIndex] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        if (!vkSetup->StopRecording(currentFrame))
            throw std::runtime_error("Failed to finish frame command buffer recording!");

        vkSetup->submitCommandBuffer(
            currentFrame,
            frameSync.getImageAvailable(currentFrame),
            frameSync.getRenderFinished(currentFrame),
            currentFence
        );
    
}

static bool presentFrame(
    VulkanSetup* vkSetup,
    Swapchain& swapchain,
    FrameSync& frameSync,
    int currentFrame,
    uint32_t imageIndex,
    bool framebufferResized)
{
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1; // We have one semaphore that presentation must wait for.

    VkSemaphore currentRenderFinishedSemaphore = frameSync.getRenderFinished(currentFrame);
    presentInfo.pWaitSemaphores = &currentRenderFinishedSemaphore; // Presentation waits until rendering has finished.

    presentInfo.swapchainCount = 1; // We are presenting to one swapchain.

    VkSwapchainKHR swapchainHandle = swapchain.getSwapchain();
    presentInfo.pSwapchains = &swapchainHandle; // The swapchain containing the image.

    presentInfo.pImageIndices = &imageIndex;

    VkResult presentResult = vkQueuePresentKHR(vkSetup->getGraphicsQueue(), &presentInfo);
    return presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR || framebufferResized;
}

static void cleanupRenderResources(
    VkDevice device,
    GraphicsPipeline& pipeline,
    GraphicsPipeline& particlePipeline,
    UIManager& ui,
    VkDescriptorPool& cameraDescriptorPool,
    VkDescriptorSetLayout& cameraDescriptorSetLayout)
{
    // Ensure the GPU is completely idle before local resources start destroying
    vkDeviceWaitIdle(device);

    // 1. Destroy graphics pipeline and pipeline layout
    pipeline.destroy();
    particlePipeline.destroy();
    ui.destroy();
    // 2. Destroy descriptor pool (also frees cameraDescriptorSet)
    if (cameraDescriptorPool != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(
            device,
            cameraDescriptorPool,
            nullptr
        );

        cameraDescriptorPool = VK_NULL_HANDLE;
    }

    // 3. Destroy descriptor set layout
    if (cameraDescriptorSetLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(
            device,
            cameraDescriptorSetLayout,
            nullptr
        );

        cameraDescriptorSetLayout = VK_NULL_HANDLE;
    }
}


/**
 * @brief Selects an available upload slot without waiting.
 *
 * @param preferredSlot The upload slot preferred by the scheduler.
 * @param slot0Status Current fence status of upload slot 0.
 * @param slot1Status Current fence status of upload slot 1.
 *
 * @return The selected slot index, or UPLOAD_SLOT_COUNT if both slots
 *         are busy.
 *
 * @throws std::runtime_error If the preferred slot is invalid or a
 *         fence query returned an unexpected error.
 */
static uint32_t selectAvailableUploadSlot(
    uint32_t preferredSlot,
    VkResult slot0Status,
    VkResult slot1Status)
{
    if (preferredSlot >= VulkanSetup::UPLOAD_SLOT_COUNT)
    {
        throw std::runtime_error("Invalid preferred upload slot!");
    }

    const uint32_t alternativeSlot =
        (preferredSlot + 1) % VulkanSetup::UPLOAD_SLOT_COUNT;

    const VkResult preferredStatus =
        (preferredSlot == 0) ? slot0Status : slot1Status;

    const VkResult alternativeStatus =
        (alternativeSlot == 0) ? slot0Status : slot1Status;

    if (preferredStatus == VK_SUCCESS)
        return preferredSlot;

    if (preferredStatus != VK_NOT_READY)
    {
        throw std::runtime_error("Failed to check preferred upload slot!");
    }

    if (alternativeStatus == VK_SUCCESS)
        return alternativeSlot;

    if (alternativeStatus != VK_NOT_READY)
    {
        throw std::runtime_error("Failed to check alternative upload slot!");
    }

    // Both slots are busy.
    return VulkanSetup::UPLOAD_SLOT_COUNT;
}

void draw(VulkanSetup* vkSetup, GLFWwindow* window)
{
    bool framebufferResized = false;
    glfwSetWindowUserPointer(window, &framebufferResized);
    glfwSetFramebufferSizeCallback(window, [](GLFWwindow* win, int, int) {
        auto* flag = static_cast<bool*>(glfwGetWindowUserPointer(win));
        if (flag) *flag = true;
    });
    VkDevice device = vkSetup->getDevice();
    VkPhysicalDevice physicalDevice = vkSetup->getPhysicalDevice();

    struct RenderedFrameMetadata
    {
        bool valid = false;
        double simulationTime = 0.0;
        uint32_t firstFrameIndex = 0;
        uint32_t secondFrameIndex = 0;
        float alpha = 0.0f;
    };

    // Added for label 4
    RenderedFrameMetadata lastRenderedMetadata;
    TemperatureAnalyticsResult temperatureSnapshot{};
    bool hasTemperatureSnapshot = false;
    double snapshotSimulationTime = 0.0;
    uint32_t snapshotFirstFrame = 0;
    uint32_t snapshotSecondFrame = 0;
    float snapshotAlpha = 0.0f;
    bool temperatureSnapshotIsStale = false;

    WindSpeedAnalyticsResult windSpeedSnapshot{};
    bool hasWindSpeedSnapshot = false;

    double windSnapshotSimulationTime = 0.0;
    uint32_t windSnapshotFirstFrame = 0;
    uint32_t windSnapshotSecondFrame = 0;
    float windSnapshotAlpha = 0.0f;

    bool windSpeedSnapshotIsStale = false;

    HumidityAnalyticsResult humiditySnapshot{};
    bool hasHumiditySnapshot = false;

    double humiditySnapshotSimulationTime = 0.0;
    uint32_t humiditySnapshotFirstFrame = 0;
    uint32_t humiditySnapshotSecondFrame = 0;
    float humiditySnapshotAlpha = 0.0f;

    bool humiditySnapshotIsStale = false;

    // 1. Create surface
    VulkanSurface surface(vkSetup->getInstance(), window, physicalDevice, vkSetup->getGraphicsFamily());

    // 2. Create swapchain
    Swapchain swapchain(surface, device);
    const uint32_t MAX_FRAMES_IN_FLIGHT = 1;

    FrameSync frameSync(
        device,
        MAX_FRAMES_IN_FLIGHT,
        swapchain.getSwapchainImageCount()
    );

    // 2.1 Get swapchain dimensions
    VkExtent2D extend = surface.getExtent();

    // 3. Create depth resources
    auto depthResourses = std::make_unique<DepthResources>(physicalDevice, device, extend);

    VkDescriptorSetLayout cameraDescriptorSetLayout = createCameraDescriptorSetLayout(device);

    // 4. Create graphics pipeline
    GraphicsPipeline particlePipeline = createParticlePipeline(
        device,
        surface.getFormat().format,
        extend,
        depthResourses->getFormat(),
        cameraDescriptorSetLayout
    );

    GraphicsPipeline pipeline = createEarthPipeline(
        device,
        surface.getFormat().format,
        extend,
        depthResourses->getFormat(),
        cameraDescriptorSetLayout
    );

    // create a renering depth attachment
    VkRenderingAttachmentInfo depthAttachment{};
    depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;

    depthAttachment.imageView = depthResourses->getImageView();
    depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;

    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;

    depthAttachment.clearValue.depthStencil = { 1.0f, 0 };   // Clear depth to 1.0

    const uint32_t slices = 64;
    const uint32_t stacks = 32;
    const float radius = 1.0f;

    std::vector<EarthVertex> vertices = generateSphereVertices(slices, stacks, radius);

    std::vector<uint32_t> indices = generateSphereIndices(slices, stacks);

    VkDeviceSize vBufferSize = sizeof(EarthVertex) * vertices.size();

    VulkanBuffer vStagingBuffer(
        device,
        physicalDevice,
        vBufferSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::CpuToGpu
    );

    vStagingBuffer.copyVector(vertices);

    VkDeviceSize iBufferSize = sizeof(uint32_t) * indices.size();

    VulkanBuffer iStagingBuffer(
        device,
        physicalDevice,
        iBufferSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::CpuToGpu
    );

    iStagingBuffer.copyVector(indices);

    // GPU only buffers
    VulkanBuffer verticesBuffer(
        device,
        physicalDevice,
        vBufferSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    VulkanBuffer indicesBuffer(
        device,
        physicalDevice,
        iBufferSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    VulkanBuffer cameraBuffer(
        device,
        physicalDevice,
        sizeof(CameraUniform),
        BufferType::Uniform,
        MemoryType::CpuToGpu
    );

    // Load Earth texture into VkImage
    Texture earthTexture(
        physicalDevice,
        device,
        vkSetup->getCommandPool(),
        vkSetup->getGraphicsQueue(),
        "assets/textures/earth.jpg"
    );

    VkDescriptorPool cameraDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet cameraDescriptorSet = VK_NULL_HANDLE;
    createCameraDescriptors(
        device,
        cameraDescriptorSetLayout,
        cameraBuffer,
        earthTexture,
        cameraDescriptorPool,
        cameraDescriptorSet
    );

    uploadGeometryBuffers(
        vkSetup,
        vStagingBuffer,
        verticesBuffer,
        vBufferSize,
        iStagingBuffer,
        indicesBuffer,
        iBufferSize
    );

    const std::filesystem::path recordingDirectory = "data";

    RecordingMetadata recordingMetadata{};
    std::string metadataError;

    if (!loadRecordingMetadata(
        recordingDirectory,
        recordingMetadata,
        metadataError)) {
        throw std::runtime_error(
            "Failed to load recording metadata: " + metadataError);
    }

    if (recordingMetadata.frames.size() < 3) {
        throw std::runtime_error(
            "Recording must contain at least three frames.");
    }

    // Desired Earth radius in render-space units.
    // This can later be controlled by the Camera & View UI.
    const float renderedEarthRadius = 1.0f;

    if (!std::isfinite(recordingMetadata.radius) ||
        recordingMetadata.radius <= 0.0)
    {
        throw std::runtime_error("Invalid recording Earth radius.");
    }

    const float renderScale =
        renderedEarthRadius /
        static_cast<float>(recordingMetadata.radius);

    Camera::Mat4 model = { {
        { { renderedEarthRadius, 0.0f, 0.0f, 0.0f } },
        { { 0.0f, renderedEarthRadius, 0.0f, 0.0f } },
        { { 0.0f, 0.0f, renderedEarthRadius, 0.0f } },
        { { 0.0f, 0.0f, 0.0f, 1.0f } }
    } };

    // ============================================
    // Step A - Map and validate the particle frame
    // ============================================
    MmapStreamer streamerA;
    MmapStreamer streamerB;
    MmapStreamer streamerC;

    FrameHeader headerA{};
    FrameHeader headerB{};
    FrameHeader headerC{};

    VkDeviceSize dataSizeA = 0;
    VkDeviceSize dataSizeB = 0;
    VkDeviceSize dataSizeC = 0;

    const std::string framePathA =
        (recordingDirectory / recordingMetadata.frames[0].file).string();

    const std::string framePathB =
        (recordingDirectory / recordingMetadata.frames[1].file).string();

    const std::string framePathC =
        (recordingDirectory / recordingMetadata.frames[2].file).string();

    const char* dataA = mapAndValidateParticleFrame(
        streamerA,
        framePathA.c_str(),
        headerA,
        dataSizeA
    );

    const char* dataB = mapAndValidateParticleFrame(
        streamerB,
        framePathB.c_str(),
        headerB,
        dataSizeB
    );

    const char* dataC = mapAndValidateParticleFrame(
        streamerC,
        framePathC.c_str(),
        headerC,
        dataSizeC
    );

    // check if the frames have compatible layuots
    if (headerA.particleCount != headerB.particleCount || headerC.particleCount != headerA.particleCount)
    {
        std::cout << "\033[31m Particle counts do not match!\n";
        throw std::runtime_error("Particle counts do not match.");
    }

    if (headerA.particleCount != recordingMetadata.particleCount) {
        throw std::runtime_error(
            "Particle count in metadata does not match binary frames.");
    }

    if (dataSizeA != dataSizeB || dataSizeC != dataSizeA)
    {
        std::cout << "\033[31m Particle data sizes do not match!\n";
        throw std::runtime_error("Particle data sizes do not match.");
    }

    if (headerB.simulationTime <= headerA.simulationTime || headerC.simulationTime <= headerB.simulationTime)
    {
        std::cout << "\033[31m Frame timestamps are not increasing!\n";
        throw std::runtime_error("Frame timestamps are not increasing.");
    }

    const VkDeviceSize expectedDataSize =
        static_cast<VkDeviceSize>(headerA.particleCount) * sizeof(Particle);

    if (dataSizeA != expectedDataSize || dataSizeB != expectedDataSize || dataSizeC != expectedDataSize)
    {
        std::cout << "\033[31m Invalid particle data size.!\n";
        throw std::runtime_error("Invalid particle data size.");
    }

    const uint32_t particleCount = headerA.particleCount;

    //==========================================
    // Step B - Create the GPU buffers
    //==========================================

    // Staging buffer for upload slot 0.
    VulkanBuffer stagingBuffer0(
        device,
        physicalDevice,
        dataSizeA,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::CpuToGpu
    );

    // Staging buffer for upload slot 1.
    VulkanBuffer stagingBuffer1(
        device,
        physicalDevice,
        dataSizeA,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::CpuToGpu
    );

    // Input frame A
    VulkanBuffer bufferA(
        device,
        physicalDevice,
        dataSizeA,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    // Input frame B
    VulkanBuffer bufferB(
        device,
        physicalDevice,
        dataSizeA,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT, // Keep for existing readback test
        MemoryType::GpuOnly
    );

    //	Third simulation frame
    VulkanBuffer bufferC(
        device,
        physicalDevice,
        dataSizeA,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        MemoryType::GpuOnly
    );


    VulkanBuffer renderQueue(
        device,
        physicalDevice,
        dataSizeA,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::GpuOnly
    );
    // Parameters for indirect drawing
    VulkanBuffer indirectDrawBuffer(
        device,
        physicalDevice,
        sizeof(VkDrawIndirectCommand),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        MemoryType::CpuToGpu
    );

    std::vector<const VulkanBuffer*> particleBuffers = {
        &bufferA,
        &bufferB
    };

    // Existing copy test
    ComputeShaders particleCopyCompute(
        device,
        particleBuffers,
        "shaders/particle_copy.comp.spv"
    );

    // New interpolation pipeline
    ComputeShaders particleInterpolationCompute(
        device,
        bufferA,
        bufferB,
        bufferC,
        renderQueue,
        indirectDrawBuffer,
        "shaders/particle_interpolate.comp.spv"
    );

    TemperatureHistogramCompute temperatureHistogramCompute(
        device,
        physicalDevice,
        renderQueue,
        particleCount,
        "shaders/temperature_histogram.comp.spv"
    );

    WindSpeedHistogramCompute windSpeedHistogramCompute(
        device,
        physicalDevice,
        renderQueue,
        particleCount,
        "shaders/wind_speed_histogram.comp.spv"
    );

    HumidityHistogramCompute humidityHistogramCompute(
        device,
        physicalDevice,
        renderQueue,
        particleCount,
        "shaders/HumidityHistogram.comp.spv"
    );

    // Initial upload of Frame A using slot 0.
    uploadParticleDataToGpu(
        vkSetup,
        0,
        stagingBuffer0,
        bufferA,
        dataA,
        dataSizeA,
        true
    );

    // Initial upload of Frame B using slot 1.
    uploadParticleDataToGpu(
        vkSetup,
        1,
        stagingBuffer1,
        bufferB,
        dataB,
        dataSizeB,
        true
    );

    // Initial upload of Frame C using slot 0 again.
    // StartUploadRecording waits until slot 0 is available.
    uploadParticleDataToGpu(
        vkSetup,
        0,
        stagingBuffer0,
        bufferC,
        dataC,
        dataSizeC,
        true
    );
    
    // We no longer need the mapped file.
    streamerA.close();
    streamerB.close();
    streamerC.close();
    // Unmap after printing.

    // ===========================================================================
    // start rendering 
    // ===========================================================================
    int currentFrame = 0;
    uint32_t imageIndex = 0;
    bool depthInitialized = false;

    Camera camera(surface.getExtent().width, surface.getExtent().height);

    UIManager ui(
        window,
        vkSetup->getInstance(),
        physicalDevice,
        device,
        vkSetup->getGraphicsFamily(),
        vkSetup->getGraphicsQueue(),
        swapchain.getSwapchainImageCount(),
        surface.getFormat().format,
        depthResourses->getFormat()
    );

    UIState uiState{};
    double lastTime = glfwGetTime();
    float  fps      = 60.0f;

    uiState.simulationTime = static_cast<double>(headerA.simulationTime);
    uiState.alpha = 0.0f;

    FrameManager frameManager(
        recordingMetadata.frames[0].frameIndex,
        headerA.simulationTime,
        recordingMetadata.frames[1].frameIndex,
        headerB.simulationTime,
        recordingMetadata.frames[2].frameIndex,
        headerC.simulationTime
    );

    const uint32_t totalFrames = static_cast<uint32_t>(recordingMetadata.frames.size());
    uiState.totalFrames = static_cast<int>(totalFrames);
    // Shared queue between the loader thread and the main thread.
    FrameLoadingQueue frameLoadingQueue;

    // Start loading frames 3 and 4 in the background.
    // Frames 0, 1, and 2 are already uploaded into GPU buffers.
    std::thread loaderThread([&]()
        {
            frameLoadingWorker(
                frameLoadingQueue,
                recordingMetadata,
                3,
                totalFrames - 3
            );
        });

    // Next upload slot to use (round-robin).
    uint32_t nextUploadSlot = 0;

    // Holds a loaded frame until its GPU upload is successfully submitted.
    QueuedFrame pendingFrame{};

    bool hasPendingFrame = false; // the frame has arrived and is waiting for GPU upload.

    uint32_t pendingFrameIndex = 0;
    uint32_t pendingBufferIndex = 0;

    bool waitingForLoadedFrame = false; // the next frame has been requested, but the loader hasn't supplied it yet.

    auto seekToFrame = [&](uint32_t targetPos)
    {
        if (totalFrames < 3) return;
        targetPos = std::min(targetPos, totalFrames - 1);

        const uint32_t targetFrameIndex = recordingMetadata.frames[targetPos].frameIndex;

        // Fast path 1: Restarting the current frame (already in VRAM). when button '<' is pressed
        if (targetFrameIndex == frameManager.getFirstFrame().frameIndex)
        {
            uiState.simulationTime = frameManager.getFirstFrame().timestamp;
            return;
        }

        // Fast path 2: Stepping to the next frame (already in VRAM)
        if (targetFrameIndex == frameManager.getSecondFrame().frameIndex)
        {
            if (targetPos == totalFrames - 1)       // Stepped onto the very last frame
            {
                uiState.simulationTime = frameManager.getSecondFrame().timestamp; // Sets the timestamp to frame 9
                uiState.isPlaying      = false;
                return;
            }
            // Normal Case: stepping from (x,x+1) to (x+1,x+2)
            if (!hasPendingFrame && !waitingForLoadedFrame) // check if x+2 is loaded into the GPU
            {
                frameManager.advancePair();     // switch the active pair to (x+1,x+2)
                uiState.simulationTime = frameManager.getFirstFrame().timestamp;    // sets the timeframe to x+1

                const uint32_t nextMetadataPosition = targetPos + 2;    // next frame to load: x+3
                if (nextMetadataPosition < totalFrames)     // if frame x+3 exists
                {
                    pendingBufferIndex    = frameManager.getAvailableBufferIndex();
                    pendingFrameIndex     = recordingMetadata.frames[nextMetadataPosition].frameIndex;
                    waitingForLoadedFrame = true;
                }
                return;
            }
        }
        // If you jump backward (e.g., to Frame 0), jump 2+ frames forward (e.g., to Frame 7), or step forward while a previous frame is still uploading
        // 1. Stop the background loader before touching the queue or GPU buffers
        {
            std::lock_guard<std::mutex> lock(frameLoadingQueue.mutex);
            frameLoadingQueue.stopRequested = true;
        }
        frameLoadingQueue.condition.notify_all();
        if (loaderThread.joinable())
            loaderThread.join();

        // 2. Ensure the GPU is not reading bufferA/B/C while we overwrite them
        vkDeviceWaitIdle(device);

        // 3. Pick a valid 3-frame window [windowStart, windowStart + 1, windowStart + 2]
        const uint32_t windowStart = std::min(targetPos, totalFrames - 3);

        FrameHeader h0 = uploadFrameToBuffer(
            vkSetup, 0, stagingBuffer0, bufferA,
            recordingMetadata.frames[windowStart].frameIndex, particleCount);

        FrameHeader h1 = uploadFrameToBuffer(
            vkSetup, 1, stagingBuffer1, bufferB,
            recordingMetadata.frames[windowStart + 1].frameIndex, particleCount);

        FrameHeader h2 = uploadFrameToBuffer(
            vkSetup, 0, stagingBuffer0, bufferC,
            recordingMetadata.frames[windowStart + 2].frameIndex, particleCount);

        // 4. Reset FrameManager and position simulationTime on targetPos
        frameManager.reset(
            recordingMetadata.frames[windowStart].frameIndex,     h0.simulationTime,
            recordingMetadata.frames[windowStart + 1].frameIndex, h1.simulationTime,
            recordingMetadata.frames[windowStart + 2].frameIndex, h2.simulationTime
        );

        if (targetPos == windowStart)
        {
            uiState.simulationTime = static_cast<double>(h0.simulationTime);
        }
        else if (targetPos == windowStart + 1)
        {
            frameManager.advancePair(); // Active pair is now (windowStart+1, windowStart+2)
            uiState.simulationTime = static_cast<double>(h1.simulationTime);
        }
        else // targetPos == totalFrames - 1 (very last frame)
        {
            frameManager.advancePair(); // Active pair is now (totalFrames-2, totalFrames-1)
            uiState.simulationTime = static_cast<double>(h2.simulationTime);
            uiState.isPlaying      = false;
        }

        // 5. Clear pending upload state and restart the loader from windowStart + 3
        pendingFrame          = QueuedFrame{};
        hasPendingFrame       = false;
        waitingForLoadedFrame = false;
        nextUploadSlot        = 1;

        {
            std::lock_guard<std::mutex> lock(frameLoadingQueue.mutex);
            while (!frameLoadingQueue.frames.empty())
                frameLoadingQueue.frames.pop();
            frameLoadingQueue.finished      = false;
            frameLoadingQueue.stopRequested = false;
            frameLoadingQueue.loadingError  = nullptr;
        }

        const uint32_t nextLoadPos = windowStart + 3;
        const uint32_t remaining   = (nextLoadPos < totalFrames) ? (totalFrames - nextLoadPos) : 0;

        loaderThread = std::thread([&, nextLoadPos, remaining]()
        {
            frameLoadingWorker(
                frameLoadingQueue,
                recordingMetadata,
                nextLoadPos,
                remaining
            );
        });
    };
    //keep the window open
    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();
        //std::cout << "sizeof(Particle) = " << sizeof(Particle) << '\n';
        updatePlaybackAndUI(lastTime, fps, uiState, ui, camera, extend, frameManager);

        if (uiState.requestSeek)
        {
            seekToFrame(static_cast<uint32_t>(std::max(0, uiState.seekTargetFrame)));
            uiState.requestSeek = false;
        }

        VkFence currentFence = VK_NULL_HANDLE;
        if (!acquireNextSwapchainImage(device, swapchain, frameSync, currentFrame, imageIndex, currentFence))
        {
            recreateSwapchain(
                window,
                device,
                physicalDevice,
                surface,
                extend,
                swapchain,
                depthResourses,
                depthAttachment,
                depthInitialized,
                camera,
                framebufferResized
            );
            continue;
        }

        if (uiState.requestTemperatureHistogram)
        {
            // Consume the request, even if analytics cannot run.
            uiState.requestTemperatureHistogram = false;

            // Analytics must only run while paused.
            if (!uiState.isPlaying && lastRenderedMetadata.valid)
            {
                bool analyticsOk = false;

                if (vkSetup->StartAnalyticsRecording())
                {
                    VkCommandBuffer analyticsCmd =
                        vkSetup->getAnalyticsCommandBuffer();

                    bool recordingOk = true;

                    const VkDeviceSize particleBufferSize =
                        static_cast<VkDeviceSize>(particleCount) *
                        sizeof(Particle);

                    // Make the previous interpolation output available to analytics.
                    Sync::bufferBarrier(
                        analyticsCmd,
                        renderQueue.getBuffer(),
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_READ_BIT,
                        0,
                        particleBufferSize
                    );

                    temperatureHistogramCompute.recordDispatch(
                        analyticsCmd,
                        uiState.temperatureColorRange.minValue,
                        uiState.temperatureColorRange.maxValue
                    );

                    if (recordingOk)
                    {
                        // Ensure analytics has finished reading renderQueue
                        // before a later interpolation writes to it.
                        Sync::bufferBarrier(
                            analyticsCmd,
                            renderQueue.getBuffer(),
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_READ_BIT,
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_WRITE_BIT,
                            0,
                            particleBufferSize
                        );

                        recordingOk =
                            temperatureHistogramCompute.recordReadback(analyticsCmd);
                    }

                    // End recording even if one of the recording operations failed.
                    bool stoppedOk = vkSetup->StopAnalyticsRecording();

                    if (recordingOk &&
                        stoppedOk &&
                        vkSetup->submitAnalyticsCommandBuffer() &&
                        vkSetup->waitForAnalyticsCompletion())
                    {
                        TemperatureAnalyticsResult newResult{};

                        //This copies the results only after successful GPU execution and readback. When playback resumes, the histogram data remains unchanged.
                        if (temperatureHistogramCompute.getResults(newResult))
                        {
                            // Keep the complete analytics snapshot.
                            temperatureSnapshot = newResult;
                            hasTemperatureSnapshot = true;
                            temperatureSnapshotIsStale = false;

                            // Store snapshot metadata.
                            snapshotSimulationTime = lastRenderedMetadata.simulationTime;
                            snapshotFirstFrame = lastRenderedMetadata.firstFrameIndex;
                            snapshotSecondFrame = lastRenderedMetadata.secondFrameIndex;
                            snapshotAlpha = lastRenderedMetadata.alpha;

                            // Transfer results to the UI.
                            uiState.hasTemperatureHistogram = true;
                            uiState.temperatureHistogramIsStale = false;

                            uiState.temperatureMin = newResult.minTemperature;
                            uiState.temperatureMax = newResult.maxTemperature;
                            uiState.temperatureValidCount = newResult.validCount;

                            for (size_t i = 0; i < 64; ++i)
                            {
                                uiState.temperatureHistogramBins[i] = newResult.bins[i];
                            }

                            uiState.temperatureSnapshotTime = snapshotSimulationTime;
                            uiState.temperatureSnapshotFirstFrame = snapshotFirstFrame;
                            uiState.temperatureSnapshotSecondFrame = snapshotSecondFrame;
                            uiState.temperatureSnapshotAlpha = snapshotAlpha;

                            analyticsOk = true;
                        }
                    }
                }

                if (!analyticsOk)
                {
                    std::cerr << "Temperature histogram generation failed.\n";
                }
            }
        }

        if (uiState.requestWindHistogram)
        {
            // Consume the request, even if analytics cannot run.
            uiState.requestWindHistogram = false;

            // Analytics must only run while paused.
            if (!uiState.isPlaying && lastRenderedMetadata.valid)
            {
                bool analyticsOk = false;

                if (vkSetup->StartAnalyticsRecording())
                {
                    VkCommandBuffer analyticsCmd =
                        vkSetup->getAnalyticsCommandBuffer();

                    const VkDeviceSize particleBufferSize =
                        static_cast<VkDeviceSize>(particleCount) *
                        sizeof(Particle);

                    // Make the previous interpolation output available to analytics.
                    Sync::bufferBarrier(
                        analyticsCmd,
                        renderQueue.getBuffer(),
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_READ_BIT,
                        0,
                        particleBufferSize
                    );

                    bool recordingOk =
                        windSpeedHistogramCompute.recordDispatch(
                            analyticsCmd,
                            uiState.windSpeedColorRange.minValue,
                            uiState.windSpeedColorRange.maxValue
                        );

                    if (recordingOk)
                    {
                        // Ensure analytics has finished reading renderQueue
                        // before a later interpolation writes to it.
                        Sync::bufferBarrier(
                            analyticsCmd,
                            renderQueue.getBuffer(),
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_READ_BIT,
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_WRITE_BIT,
                            0,
                            particleBufferSize
                        );

                        recordingOk =
                            windSpeedHistogramCompute.recordReadback(analyticsCmd);

                    }

                    // End recording even if a recording operation failed.
                    bool stoppedOk = vkSetup->StopAnalyticsRecording();

                    if (recordingOk &&
                        stoppedOk &&
                        vkSetup->submitAnalyticsCommandBuffer() &&
                        vkSetup->waitForAnalyticsCompletion())
                    {
                        WindSpeedAnalyticsResult newResult{};

                        bool resultsRead = windSpeedHistogramCompute.getResults(newResult);

                        std::cerr << "[Wind] getResults = "
                            << resultsRead << '\n';

                        if (resultsRead)
                        {
                            uint64_t totalParticlesInBins = 0;

                            for (uint32_t count : newResult.bins)
                            {
                                totalParticlesInBins += count;
                            }

                            std::cerr << "[Wind] Total histogram bin count = "
                                << totalParticlesInBins << '\n';
                            // Keep the complete wind analytics snapshot.
                            windSpeedSnapshot = newResult;
                            hasWindSpeedSnapshot = true;
                            windSpeedSnapshotIsStale = false;

                            // Store snapshot metadata.
                            windSnapshotSimulationTime =
                                lastRenderedMetadata.simulationTime;

                            windSnapshotFirstFrame =
                                lastRenderedMetadata.firstFrameIndex;

                            windSnapshotSecondFrame =
                                lastRenderedMetadata.secondFrameIndex;

                            windSnapshotAlpha =
                                lastRenderedMetadata.alpha;

                            // Transfer results to the UI.
                            uiState.hasWindHistogram = true;
                            uiState.windHistogramIsStale = false;

                            for (size_t i = 0; i < 64; ++i)
                            {
                                uiState.windHistogramBins[i] =
                                    newResult.bins[i];
                            }

                            uiState.windSnapshotTime =
                                windSnapshotSimulationTime;

                            uiState.windSnapshotFirstFrame =
                                windSnapshotFirstFrame;

                            uiState.windSnapshotSecondFrame =
                                windSnapshotSecondFrame;

                            uiState.windSnapshotAlpha =
                                windSnapshotAlpha;

                            analyticsOk = true;
                        }
                    }
                }

                if (!analyticsOk)
                {
                    std::cerr << "Wind speed histogram generation failed.\n";
                }
            }
        }


        if (uiState.requestHumidityHistogram)
        {
            // Consume the request, even if analytics cannot run.
            uiState.requestHumidityHistogram = false;

            // Analytics must only run while paused.
            if (!uiState.isPlaying && lastRenderedMetadata.valid)
            {
                bool analyticsOk = false;

                if (vkSetup->StartAnalyticsRecording())
                {
                    VkCommandBuffer analyticsCmd =
                        vkSetup->getAnalyticsCommandBuffer();

                    const VkDeviceSize particleBufferSize =
                        static_cast<VkDeviceSize>(particleCount) *
                        sizeof(Particle);

                    // Make the previous interpolation output available to analytics.
                    Sync::bufferBarrier(
                        analyticsCmd,
                        renderQueue.getBuffer(),
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_READ_BIT,
                        0,
                        particleBufferSize
                    );

                    // Humidity q is reconstructed in the range 0.0–0.1.
                    bool recordingOk =
                        humidityHistogramCompute.recordDispatch(
                            analyticsCmd,
                            uiState.humidityColorRange.minValue,
                            uiState.humidityColorRange.maxValue
                        );

                    if (recordingOk)
                    {
                        // Ensure analytics has finished reading renderQueue
                        // before a later interpolation writes to it.
                        Sync::bufferBarrier(
                            analyticsCmd,
                            renderQueue.getBuffer(),
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_READ_BIT,
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_WRITE_BIT,
                            0,
                            particleBufferSize
                        );

                        recordingOk =
                            humidityHistogramCompute.recordReadback(analyticsCmd);
                    }

                    // End recording even if a recording operation failed.
                    bool stoppedOk = vkSetup->StopAnalyticsRecording();

                    if (recordingOk &&
                        stoppedOk &&
                        vkSetup->submitAnalyticsCommandBuffer() &&
                        vkSetup->waitForAnalyticsCompletion())
                    {
                        HumidityAnalyticsResult newResult{};

                        bool resultsRead =
                            humidityHistogramCompute.getResults(newResult);

                        std::cerr << "[Humidity] getResults = "
                            << resultsRead << '\n';

                        if (resultsRead)
                        {
                            uint64_t totalParticlesInBins = 0;

                            for (uint32_t count : newResult.bins)
                            {
                                totalParticlesInBins += count;
                            }

                            std::cerr << "[Humidity] Total histogram bin count = "
                                << totalParticlesInBins << '\n';

                            // Keep the complete humidity analytics snapshot.
                            humiditySnapshot = newResult;
                            hasHumiditySnapshot = true;
                            humiditySnapshotIsStale = false;

                            // Store snapshot metadata.
                            humiditySnapshotSimulationTime =
                                lastRenderedMetadata.simulationTime;

                            humiditySnapshotFirstFrame =
                                lastRenderedMetadata.firstFrameIndex;

                            humiditySnapshotSecondFrame =
                                lastRenderedMetadata.secondFrameIndex;

                            humiditySnapshotAlpha =
                                lastRenderedMetadata.alpha;

                            // Transfer results to the UI.
                            uiState.hasHumidityHistogram = true;
                            uiState.humidityHistogramIsStale = false;

                            uiState.humidityMin = newResult.minHumidity;
                            uiState.humidityMax = newResult.maxHumidity;
                            uiState.humidityValidCount = newResult.validCount;

                            for (size_t i = 0; i < 64; ++i)
                            {
                                uiState.humidityHistogramBins[i] =
                                    newResult.bins[i];
                            }

                            uiState.humiditySnapshotTime =
                                humiditySnapshotSimulationTime;

                            uiState.humiditySnapshotFirstFrame =
                                humiditySnapshotFirstFrame;

                            uiState.humiditySnapshotSecondFrame =
                                humiditySnapshotSecondFrame;

                            uiState.humiditySnapshotAlpha =
                                humiditySnapshotAlpha;

                            analyticsOk = true;
                        }
                    }
                }

                if (!analyticsOk)
                {
                    std::cerr << "Humidity histogram generation failed.\n";
                }
            }
        }


        // Check whether the active frame pair has finished.
        
        // Check whether the active frame pair has reached its time boundary.
        // Do not advance while another frame is waiting for upload.
        if (uiState.isPlaying &&
            !hasPendingFrame &&
            !waitingForLoadedFrame &&
            uiState.simulationTime >=
            static_cast<double>(frameManager.getSecondFrame().timestamp))
        {
            const uint32_t lastFrameIndex = recordingMetadata.frames.back().frameIndex;

            // Have we reached the final frame?
            if (frameManager.getSecondFrame().frameIndex >= lastFrameIndex)
            {
                if (uiState.loopPlayback)
                {
                    std::cout << "\nRestarting simulation from Frame 0...\n";

                    seekToFrame(0);
                    uiState.alpha = 0.0f;
                    uiState.currentFrame = static_cast<int>(frameManager.getFirstFrame().frameIndex);

                    std::cout << "Simulation restarted successfully.\n";
                }
                else
                {
                    uiState.simulationTime =
                        static_cast<double>(frameManager.getSecondFrame().timestamp);

                    uiState.isPlaying = false;

                    std::cout << "\nSimulation finished.\n";
                }
            }
            else
            {
                std::cout << "\nAdvancing simulation frame pair...\n";

                // Move to the next pair.
                frameManager.advancePair();

                // Find the metadata position of the new second frame.
                auto currentFrameIterator = std::find_if(
                    recordingMetadata.frames.begin(),
                    recordingMetadata.frames.end(),
                    [&](const RecordingFrameInfo& frame)
                    {
                        return frame.frameIndex ==
                            frameManager.getSecondFrame().frameIndex;
                    }
                );

                if (currentFrameIterator == recordingMetadata.frames.end())
                {
                    throw std::runtime_error(
                        "Active frame was not found in recording metadata."
                    );
                }

                const uint32_t currentMetadataPosition =
                    static_cast<uint32_t>(
                        std::distance(
                            recordingMetadata.frames.begin(),
                            currentFrameIterator
                        )
                        );

                const uint32_t nextMetadataPosition =
                    currentMetadataPosition + 1;

                // Only request another frame if one actually exists.
                if (nextMetadataPosition < totalFrames)
                {
                    pendingBufferIndex =
                        frameManager.getAvailableBufferIndex();

                    pendingFrameIndex =
                        recordingMetadata.frames[nextMetadataPosition].frameIndex;

                    waitingForLoadedFrame = true;

                    std::cout << "Requesting frame "
                        << pendingFrameIndex << " from background loader.\n";
                }
            }
        }

        // --------------------------------------------------
        // Check whether the background loader has produced
        // the frame we are waiting for.
        // --------------------------------------------------

        if (waitingForLoadedFrame)
        {
            FrameLoadStatus loadStatus =
                tryGetNextLoadedFrame(frameLoadingQueue, pendingFrame);

            if (loadStatus == FrameLoadStatus::Ready)
            {
                if (pendingFrame.loadedFrame.header.particleCount != particleCount)
                {
                    throw std::runtime_error(
                        "Loaded frame particle count does not match GPU buffers!"
                    );
                }

                hasPendingFrame = true;
                waitingForLoadedFrame = false;

                std::cout << "Frame "
                    << pendingFrameIndex
                    << " retrieved from background loader.\n";
            }
            else if (loadStatus == FrameLoadStatus::NotReady)
            {
                // Allow playback to continue through the currently available pair.
                // Only pause at its boundary if the next frame is still loading.
                const double boundaryTime =
                    frameManager.getSecondFrame().timestamp;

                if (uiState.simulationTime > boundaryTime)
                {
                    uiState.simulationTime = boundaryTime;
                }
            }
            else if (loadStatus == FrameLoadStatus::Finished)
            {
                throw std::runtime_error(
                    "Background loader finished before the expected frame arrived!"
                );
            }
        }

        // --------------------------------------------------
        // Attempt to upload a pending frame.
        // This section runs on every loop iteration.
        // --------------------------------------------------

        if (hasPendingFrame)
        {
            // Select the destination GPU buffer.
            VulkanBuffer* destinationBuffer = nullptr;

            switch (pendingBufferIndex)
            {
            case 0: destinationBuffer = &bufferA; break;
            case 1: destinationBuffer = &bufferB; break;
            case 2: destinationBuffer = &bufferC; break;

            default:
                throw std::runtime_error("Invalid pending buffer index!");
            }

            // Check both upload slots without waiting.
            uint32_t activeUploadSlot = nextUploadSlot;

            VkResult status0 = vkSetup->getUploadFenceStatus(0);
            VkResult status1 = vkSetup->getUploadFenceStatus(1);

            activeUploadSlot = selectAvailableUploadSlot(
                nextUploadSlot,
                status0,
                status1
            );

            bool uploadSlotAvailable =
                activeUploadSlot < VulkanSetup::UPLOAD_SLOT_COUNT;

            if (!uploadSlotAvailable)
            {
                std::cout << "Both upload slots are busy. "
                    << "The pending frame will be retried later.\n";
            }

            // Upload only when a slot is available.
            if (uploadSlotAvailable)
            {
                VulkanBuffer& activeStagingBuffer =
                    (activeUploadSlot == 0) ? stagingBuffer0 : stagingBuffer1;

                VkDeviceSize particleDataSize = pendingFrame.loadedFrame.particleDataSize;

                auto uploadStart = std::chrono::steady_clock::now();

                VkResult uploadResult = uploadParticleDataToGpu(
                    vkSetup,
                    activeUploadSlot,
                    activeStagingBuffer,
                    *destinationBuffer,
                    pendingFrame.loadedFrame.particleData.get(),
                    particleDataSize,
                    false
                );

                
                if (uploadResult == VK_SUCCESS)
                {
                    auto tAfterUpload = std::chrono::steady_clock::now();

                    // Update metadata only after the upload was submitted.
                    frameManager.setAvailableBufferFrame(
                        pendingFrame.metadata.frameIndex,
                        pendingFrame.metadata.simulationTime
                    );

                    // Prepare the other slot for the next upload.
                    nextUploadSlot = (activeUploadSlot + 1) % VulkanSetup::UPLOAD_SLOT_COUNT;

                    // The pending frame is no longer needed.
                    pendingFrame = QueuedFrame{};
                    hasPendingFrame = false;

                    auto tAfterFree = std::chrono::steady_clock::now();

                    double uploadCallMs = std::chrono::duration<double, std::milli>(tAfterUpload - uploadStart).count();
                    double freeMs       = std::chrono::duration<double, std::milli>(tAfterFree - tAfterUpload).count();
                    std::cout << "[Timing] uploadCall=" << uploadCallMs
                            << " ms | free=" << freeMs << " ms\n";

                    std::cout << "Uploaded frame "
                        << pendingFrameIndex
                        << " into buffer "
                        << pendingBufferIndex
                        << " using slot "
                        << activeUploadSlot
                        << '\n';
                }
                else if (uploadResult != VK_NOT_READY)
                {
                    throw std::runtime_error(
                        "Failed to submit pending particle upload!"
                    );
                }
            }
        }

        // Update interpolation values for the current active pair.
        uiState.alpha = frameManager.getAlpha(uiState.simulationTime);

        uiState.currentFrame = static_cast<int>(frameManager.getFirstFrame().frameIndex);

        processCameraInputAndUpdateBuffer(window, ui, uiState, camera, cameraBuffer);

        ColorMappingRange activeColorRange{};

        switch (uiState.colorMapMode)
        {
        case 0:
            activeColorRange = uiState.temperatureColorRange;
            break;

        case 1:
            activeColorRange = uiState.windSpeedColorRange;
            break;

        case 2:
            activeColorRange = uiState.humidityColorRange;
            break;

        case 3:
            activeColorRange = uiState.latentHeatColorRange;
            break;

        default:
            throw std::runtime_error("Invalid color map mode.");
        }

        recordAndSubmitFrame(
            vkSetup,
            swapchain,
            frameSync,
            extend,
            *depthResourses,
            depthAttachment,
            depthInitialized,
            pipeline,
            particlePipeline,
            cameraDescriptorSet,
            verticesBuffer,
            indicesBuffer,
            static_cast<uint32_t>(indices.size()),
            model,
            renderScale,
            uiState.colorMapMode,
            activeColorRange.minValue,
            activeColorRange.maxValue,

            particleInterpolationCompute,
            renderQueue,
            particleCount,
            uiState.alpha,
            frameManager.getActivePairIndex(),

            ui,
            currentFrame,
            imageIndex,
            currentFence,
            indirectDrawBuffer,
            camera.getFrustumPlanes()
        );

        lastRenderedMetadata.valid = true;
        lastRenderedMetadata.simulationTime = uiState.simulationTime;
        lastRenderedMetadata.firstFrameIndex =
            frameManager.getFirstFrame().frameIndex;
        lastRenderedMetadata.secondFrameIndex =
            frameManager.getSecondFrame().frameIndex;
        lastRenderedMetadata.alpha = uiState.alpha;

        if (hasTemperatureSnapshot)
        {
            constexpr double timeEpsilon = 1e-9;
            constexpr float alphaEpsilon = 1e-6f;

            const bool stateChanged =
                std::abs(lastRenderedMetadata.simulationTime -
                    snapshotSimulationTime) > timeEpsilon ||
                lastRenderedMetadata.firstFrameIndex != snapshotFirstFrame ||
                lastRenderedMetadata.secondFrameIndex != snapshotSecondFrame ||
                std::abs(lastRenderedMetadata.alpha -
                    snapshotAlpha) > alphaEpsilon;

            if (stateChanged)
            {
                temperatureSnapshotIsStale = true;
                uiState.temperatureHistogramIsStale = true;
            }
        }

        if (hasWindSpeedSnapshot)
        {
            constexpr double timeEpsilon = 1e-9;
            constexpr float alphaEpsilon = 1e-6f;

            const bool stateChanged =
                std::abs(lastRenderedMetadata.simulationTime -
                    windSnapshotSimulationTime) > timeEpsilon ||
                lastRenderedMetadata.firstFrameIndex != windSnapshotFirstFrame ||
                lastRenderedMetadata.secondFrameIndex != windSnapshotSecondFrame ||
                std::abs(lastRenderedMetadata.alpha -
                    windSnapshotAlpha) > alphaEpsilon;

            if (stateChanged)
            {
                windSpeedSnapshotIsStale = true;
                uiState.windHistogramIsStale = true;
            }
        }


        if (hasHumiditySnapshot)
        {
            constexpr double timeEpsilon = 1e-9;
            constexpr float alphaEpsilon = 1e-6f;

            const bool timeChanged =
                std::abs(
                    lastRenderedMetadata.simulationTime -
                    humiditySnapshotSimulationTime
                ) > timeEpsilon;

            const bool framesChanged =
                lastRenderedMetadata.firstFrameIndex !=
                humiditySnapshotFirstFrame ||
                lastRenderedMetadata.secondFrameIndex !=
                humiditySnapshotSecondFrame;

            const bool alphaChanged =
                std::abs(
                    lastRenderedMetadata.alpha -
                    humiditySnapshotAlpha
                ) > alphaEpsilon;

            if (timeChanged || framesChanged || alphaChanged)
            {
                humiditySnapshotIsStale = true;
                uiState.humidityHistogramIsStale = true;
            }
        }


        if (presentFrame(vkSetup, swapchain, frameSync, currentFrame, imageIndex, framebufferResized))
        {
            recreateSwapchain(
                window,
                device,
                physicalDevice,
                surface,
                extend,
                swapchain,
                depthResourses,
                depthAttachment,
                depthInitialized,
                camera,
                framebufferResized
            );
        }
        
        currentFrame = (currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
    }

    // Request the loader thread to stop.
    {
        std::lock_guard<std::mutex> lock(frameLoadingQueue.mutex);
        frameLoadingQueue.stopRequested = true;
    }

    // Wake the worker if it is waiting for queue space.
    frameLoadingQueue.condition.notify_all();

    // Wait until the loader thread exits.
    if (loaderThread.joinable())
        loaderThread.join();

    // Wait for all submitted GPU operations to finish before destroying resources.
    VkResult result = vkDeviceWaitIdle(device);

    if (result != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to wait for Vulkan device idle during cleanup!");
    }

    cleanupRenderResources(
        device,
        pipeline,
        particlePipeline,
        ui,
        cameraDescriptorPool,
        cameraDescriptorSetLayout
    );
}

int runVisualizer()
{
    //initialize GLFW
    if (!glfwInit())
    {
        std::cout << "\033[31m GLFW initialization failed!\n";
        return -1;
    }

    //disable openGL
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    
    //create a window
    GLFWwindow* window = glfwCreateWindow(
        1280,
        720,
        "4D Climate Visualizer",
        nullptr,
        nullptr
    );

    if (!window)
    {
        std::cout << "\033[31mWindow creation failed!\n";
        glfwTerminate();
        return -1;
    }

    std::cout << "\033[32m Window created successfully! \033[0m \n";

    //create extensions to connect to vulkan instanse 
    uint32_t extintionCount = 0;
    const char** extensions = glfwGetRequiredInstanceExtensions(&extintionCount);

    if (!extensions)
    {
        std::cout << "\033[31mFailed to get GLFW Vulkan extensions!\n";

        glfwDestroyWindow(window);
        glfwTerminate();
        return -1;
    }

    //add a scope so the vulkan setup get destroyed before the GLFW window
    {
        //connect to the vulkan setup
        VulkanSetup vkSetup(extintionCount, extensions);

        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(vkSetup.getPhysicalDevice(), &properties);
        // Check GPU timestamp resolution.
        std::cout << "Timestamp period: "
            << properties.limits.timestampPeriod
            << " ns per tick\n";

        // Check timestamp support for the graphics queue family.
        uint32_t queueFamilyCount = 0;

        vkGetPhysicalDeviceQueueFamilyProperties(
            vkSetup.getPhysicalDevice(),
            &queueFamilyCount,
            nullptr
        );

        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);

        vkGetPhysicalDeviceQueueFamilyProperties(
            vkSetup.getPhysicalDevice(),
            &queueFamilyCount,
            queueFamilies.data()
        );

        uint32_t graphicsFamily = vkSetup.getGraphicsFamily();

        if (graphicsFamily < queueFamilyCount)
        {
            std::cout << "Graphics queue timestamp valid bits: "
                << queueFamilies[graphicsFamily].timestampValidBits
                << '\n';
        }
        
        std::cout << " \033[34m \n ";
        std::cout
            << "Maximum storage buffer range: "
            << properties.limits.maxStorageBufferRange
            << " bytes\n";

        std::cout << "Maximum compute workgroup count X: "
            << properties.limits.maxComputeWorkGroupCount[0] << '\n';

        std::cout << "\n \033[0m";

        vkSetup.createCommandBuffers();

        if (!vkSetup.createAnalyticsCommandBuffer())
        {
            throw std::runtime_error(
                "Failed to create analytics command buffer!"
            );
        }

        if (!vkSetup.createAnalyticsFence())
        {
            throw std::runtime_error(
                "Failed to create analytics fence!"
            );
        }

        for (uint32_t slot = 0; slot < VulkanSetup::UPLOAD_SLOT_COUNT; ++slot)
        {
            if (!vkSetup.createUploadCommandBuffer(slot))
                throw std::runtime_error("Failed to create upload command buffer!");

            if (!vkSetup.createUploadFence(slot))
                throw std::runtime_error("Failed to create upload fence!");
        }

        vkSetup.createComputeCommandBuffers(1);
        draw(&vkSetup, window);
    }
    
    glfwDestroyWindow(window);
    glfwTerminate();

    return 0;
}

int main()
{
    runVisualizer();
    return 0;
}