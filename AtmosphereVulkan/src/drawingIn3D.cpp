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
    std::vector<VkVertexInputBindingDescription> particleBindings = {
        EarthVertex::getBindingDescription()
    };

    auto particleAttrs = EarthVertex::getAttributeDescriptions();
    std::vector<VkVertexInputAttributeDescription> particleAttributes(
        particleAttrs.begin(),
        particleAttrs.end()
    );

    GraphicsPipelineConfig particleConfig{};
    particleConfig.topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    particleConfig.depthWriteEnable = VK_FALSE; // Depth-tested against Earth, but particles don't block each other
    particleConfig.blendingEnable = VK_TRUE;    // Smooth alpha blending for soft circular dots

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

static const char* mapAndValidateParticleFrame(
    MmapStreamer& particleStreamer,
    const char* filepath,
    FrameHeader& frameHeader,
    VkDeviceSize& particleDataSize)
{
    constexpr uint32_t FRAME_FILE_MAGIC = 0x434C494D; // "CLIM"
    constexpr uint32_t FRAME_FILE_VERSION = 1;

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
        << frameHeader.timestampUnix << '\n';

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

static void uploadParticleDataToGpu(
    VulkanSetup* vkSetup,
    VulkanBuffer& stagingBuffer,
    const VulkanBuffer& bufferA,
    const char* particleData,
    VkDeviceSize particleDataSize)
{
    // Copy particle bytes from the mapped file into staging memory.
    stagingBuffer.copyTo(
        particleData,
        particleDataSize
    );

    // ==========================================
    // Step C - Record the GPU copy
    // ==========================================

    if (!vkSetup->StartRecording(0))
    {
        throw std::runtime_error("Failed to start particle upload command buffer!");
    }

    VkCommandBuffer commandBuffer = vkSetup->getCommandBuffer(0);

    VkBufferCopy copyRegion{};
    copyRegion.srcOffset = 0;
    copyRegion.dstOffset = 0;
    copyRegion.size = particleDataSize;

    vkCmdCopyBuffer(
        commandBuffer,
        stagingBuffer.getBuffer(),
        bufferA.getBuffer(),
        1,
        &copyRegion
    );

    Sync::bufferBarrier(
        commandBuffer,
        bufferA.getBuffer(),

        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,

        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,

        0,
        particleDataSize
    );

    if (!vkSetup->StopRecording(0))
    {
        throw std::runtime_error("Failed to finish particle upload command buffer!");
    }

    vkSetup->submitCommandBuffer(0);

    // Wait until the GPU has completed the upload.
    VkResult uploadResult = vkQueueWaitIdle(vkSetup->getGraphicsQueue());

    if (uploadResult != VK_SUCCESS)
    {
        throw std::runtime_error("Particle upload failed!");
    }

    std::cout << "Particle upload completed successfully!\n";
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

static void executeParticleComputeAndReadback(
    VulkanSetup* vkSetup,
    ComputeShaders& particleCompute,
    const VulkanBuffer& bufferB,
    const VulkanBuffer& readbackBuffer,
    uint32_t particleCount,
    VkDeviceSize particleDataSize)
{
    uint32_t groupX = (particleCount + 63) / 64;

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
    VulkanBuffer& readbackBuffer,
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

static void updatePlaybackAndUI(
    double& lastTime,
    float& fps,
    UIState& uiState,
    UIManager& ui,
    Camera& camera,
    VkExtent2D extend)
{
    double now       = glfwGetTime();
    float  deltaTime = static_cast<float>(now - lastTime);
    lastTime         = now;
    if (deltaTime > 0.0f) fps = 0.9f * fps + 0.1f * (1.0f / deltaTime);

    if (uiState.isPlaying)
    {
        uiState.alpha += deltaTime * uiState.playbackSpeed;
        if (uiState.alpha >= 1.0f)
        {
            uiState.alpha -= 1.0f;
            uiState.currentFrame++;
            if (uiState.currentFrame >= uiState.totalFrames)
            {
                uiState.currentFrame = uiState.loopPlayback ? 0 : uiState.totalFrames - 1;
                if (!uiState.loopPlayback) uiState.isPlaying = false;
            }
        }
    }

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
    Camera& camera,
    VulkanBuffer& cameraBuffer)
{
    //angleX += 0.01f;
    //angleY += 0.01f;

    if (!ui.wantsMouse() && glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS)
    {
        double mouseX, mouseY;

        glfwGetCursorPos(window, &mouseX, &mouseY);

        camera.updateCameraYaw(mouseX, mouseY);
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
    const VulkanBuffer& particleBuffer,
    uint32_t particleDrawCount,
    UIManager& ui,
    int currentFrame,
    uint32_t imageIndex,
    VkFence currentFence)
{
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

    // render the image
    if (vkSetup->StartRecording(currentFrame))
    {
        VkCommandBuffer commandBuffer = vkSetup->getCommandBuffer(currentFrame);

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

        VkBuffer particleBufferHandle = particleBuffer.getBuffer();
        VkDeviceSize particleOffset = 0;
        vkCmdBindVertexBuffers(
            commandBuffer,
            0,
            1,
            &particleBufferHandle,
            &particleOffset
        );

        vkCmdDraw(
            commandBuffer,
            particleDrawCount, // Number of particles
            1,                 // 1 instance
            0,                 // First vertex
            0                  // First instance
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

        vkSetup->StopRecording(currentFrame);
        vkSetup->submitCommandBuffer(
            currentFrame,
            frameSync.getImageAvailable(currentFrame),
            frameSync.getRenderFinished(currentFrame),
            currentFence
        );
    }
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

    Camera::Mat4 model = { {
        {{1.0f, 0.0f, 0.0f, 0.0f}},
        {{0.0f, 1.0f, 0.0f, 0.0f}},
        {{0.0f, 0.0f, 1.0f, 0.0f}},
        {{0.0f, 0.0f, 0.0f, 1.0f}}
    } };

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

    // Before:
    // std::vector<Particle> particles = generateTestParticles(5000, radius);

    // After:
    std::vector<Particle> particles = loadParticlesFromBin("data/frame_000000.bin");

    VkDeviceSize pBufferSize = sizeof(Particle) * particles.size();

    VulkanBuffer pStagingBuffer(
        device,
        physicalDevice,
        pBufferSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::CpuToGpu
    );

    pStagingBuffer.copyVector(particles);

    VulkanBuffer particleBuffer(
        device,
        physicalDevice,
        pBufferSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        MemoryType::GpuOnly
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

    uploadInitialBuffers(
        vkSetup,
        vStagingBuffer,
        verticesBuffer,
        vBufferSize,
        iStagingBuffer,
        indicesBuffer,
        iBufferSize,
        pStagingBuffer,
        particleBuffer,
        pBufferSize
    );

    // ============================================
    // Step A - Map and validate the particle frame
    // ============================================

    MmapStreamer particleStreamer;
    FrameHeader frameHeader{};
    VkDeviceSize particleDataSize = 0;

    const char* particleData = mapAndValidateParticleFrame(
        particleStreamer,
        "data/frame_000000.bin",
        frameHeader,
        particleDataSize
    );

    //==========================================
    // Step B - Create the two buffers
    //==========================================

    // Map and validate the file
    VulkanBuffer stagingBuffer(
        device,
        physicalDevice,
        particleDataSize,
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::CpuToGpu
    );

    // 	Input particle data
    VulkanBuffer bufferA(
        device,
        physicalDevice,
        particleDataSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    // 	Compute output
    VulkanBuffer bufferB(
        device,
        physicalDevice,
        particleDataSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::GpuOnly
    );

    //	Additional simulation buffer
    VulkanBuffer bufferC(
        device,
        physicalDevice,
        particleDataSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    // Particle data prepared for rendering
    VulkanBuffer renderQueue(
        device,
        physicalDevice,
        particleDataSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    // Parameters for indirect drawing
    VulkanBuffer indirectDrawBuffer(
        device,
        physicalDevice,
        sizeof(VkDrawIndirectCommand),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    std::vector<const VulkanBuffer*> particleBuffers =
    {
        &bufferA,
        &bufferB,
        &bufferC
    };

    ComputeShaders particleCompute(
        device,
        particleBuffers,
        "shaders/particle_copy.comp.spv"
    );

    uploadParticleDataToGpu(
        vkSetup,
        stagingBuffer,
        bufferA,
        particleData,
        particleDataSize
    );

    const Particle* originalParticles =
        reinterpret_cast<const Particle*>(particleData);

    printOriginalCpuParticles(originalParticles, frameHeader.particleCount);

    // We no longer need the mapped file.
    //particleStreamer.close();

    // for testing, get the data back to check if its ok
    // --------------------------------------------------------------
    VulkanBuffer readbackBuffer(
        device,
        physicalDevice,
        particleDataSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        MemoryType::GpuToCpu
    );
    // --------------------------------------------------------------

    // Use the actual number from ParticleFileHeader.
    uint32_t particleCount = frameHeader.particleCount;

    executeParticleComputeAndReadback(
        vkSetup,
        particleCompute,
        bufferB,
        readbackBuffer,
        particleCount,
        particleDataSize
    );

    // ==========================================
    // Temporary CPU readback test
    // ==========================================
    verifyParticleComputeReadback(
        device,
        readbackBuffer,
        originalParticles,
        particleCount
    );

    // We no longer need the mapped file.
    particleStreamer.close();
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

    //keep the window open
    while (!glfwWindowShouldClose(window))
    {
        glfwPollEvents();

        updatePlaybackAndUI(lastTime, fps, uiState, ui, camera, extend);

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

        processCameraInputAndUpdateBuffer(window, ui, camera, cameraBuffer);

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
            particleBuffer,
            static_cast<uint32_t>(particles.size()),
            ui,
            currentFrame,
            imageIndex,
            currentFence
        );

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
        vkSetup.createCommandBuffers();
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