#include "TemperatureHistogramCompute.h"
#include "Synchronization.h"
#include <iostream>
#include <stdexcept>
#include <limits>
#include <vector>
#include <fstream>
#include <cstring>
#include <cmath>

namespace
{
    std::vector<char> readAnalyticsShader(
        const std::string& filename)
    {
        std::ifstream file(
            filename,
            std::ios::ate | std::ios::binary
        );

        if (!file.is_open())
        {
            throw std::runtime_error(
                "Failed to open analytics shader: " + filename
            );
        }

        const std::streamsize fileSize = file.tellg();

        if (fileSize <= 0 ||
            fileSize % 4 != 0)
        {
            throw std::runtime_error(
                "Invalid SPIR-V shader file: " + filename
            );
        }

        std::vector<char> buffer(
            static_cast<size_t>(fileSize)
        );

        file.seekg(0);

        if (!file.read(buffer.data(), fileSize))
        {
            throw std::runtime_error(
                "Failed to read analytics shader: " + filename
            );
        }

        return buffer;
    }
}

TemperatureHistogramCompute::TemperatureHistogramCompute(
    VkDevice device,
    VkPhysicalDevice physicalDevice,
    const VulkanBuffer& renderQueue,
    uint32_t particleCount,
    const std::string& histogramShader
)
    : device(device),
    particleCount(particleCount)
{
    // --------------------------------------------------
    // 1. Validate input
    // --------------------------------------------------

    if (device == VK_NULL_HANDLE ||
        physicalDevice == VK_NULL_HANDLE)
    {
        throw std::invalid_argument(
            "Invalid Vulkan device."
        );
    }

    if (particleCount == 0)
    {
        throw std::invalid_argument(
            "Particle count cannot be zero."
        );
    }

    if (renderQueue.getBuffer() == VK_NULL_HANDLE)
    {
        throw std::invalid_argument(
            "Invalid render queue buffer."
        );
    }

    constexpr VkDeviceSize PARTICLE_SIZE = 48;

    if (particleCount >
        std::numeric_limits<VkDeviceSize>::max() / PARTICLE_SIZE)
    {
        throw std::overflow_error(
            "Particle buffer size overflow."
        );
    }

    const VkDeviceSize requiredParticleSize =
        static_cast<VkDeviceSize>(particleCount) * PARTICLE_SIZE;

    if (renderQueue.getSize() < requiredParticleSize)
    {
        throw std::invalid_argument(
            "Render queue is smaller than the particle data."
        );
    }

    // --------------------------------------------------
    // 2. Calculate workgroup count
    // --------------------------------------------------

    workgroupCount = particleCount / 256u + (particleCount % 256u != 0u ? 1u : 0u);


    // --------------------------------------------------
// 3. Check device limits
// --------------------------------------------------

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(
        physicalDevice,
        &properties
    );

    const VkDeviceSize histogramBufferSize =
        sizeof(TemperatureAnalyticsResult);

    const VkDeviceSize readbackBufferSize =
        sizeof(TemperatureAnalyticsResult);

    if (workgroupCount >
        properties.limits.maxComputeWorkGroupCount[0])
    {
        throw std::runtime_error(
            "Temperature analytics exceeds compute dispatch limits."
        );
    }

    if (histogramBufferSize >
        properties.limits.maxStorageBufferRange ||
        requiredParticleSize >
        properties.limits.maxStorageBufferRange)
    {
        throw std::runtime_error(
            "Temperature analytics exceeds storage buffer limits."
        );
    }

    // --------------------------------------------------
    // 4. Create histogram buffer
    // --------------------------------------------------

    histogramBuffer = std::make_unique<VulkanBuffer>(
        device,
        physicalDevice,
        histogramBufferSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        MemoryType::GpuOnly
    );

    // --------------------------------------------------
    // 5. Create CPU readback buffer
    // --------------------------------------------------

    readbackBuffer = std::make_unique<VulkanBuffer>(
        device,
        physicalDevice,
        readbackBufferSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        MemoryType::GpuToCpu
    );

    // --------------------------------------------------
    // 6. Validate allocations
    // --------------------------------------------------

    if (histogramBuffer->getBuffer() == VK_NULL_HANDLE ||
        readbackBuffer->getBuffer() == VK_NULL_HANDLE ||
        readbackBuffer->getMappedPtr() == nullptr)
    {
        throw std::runtime_error(
            "Failed to create temperature analytics buffers."
        );
    }
    // --------------------------------------------------
    // 9. Create descriptor layouts
    // --------------------------------------------------

    if (!createDescriptorLayouts())
    {
        cleanupVulkanResources();
        throw std::runtime_error(
            "Failed to create analytics descriptor layouts."
        );
    }

    // --------------------------------------------------
    // 10. Create descriptor pool and sets
    // --------------------------------------------------

    if (!createDescriptorPoolAndSets())
    {
        cleanupVulkanResources();
        throw std::runtime_error(
            "Failed to create analytics descriptor sets."
        );
    }

    // --------------------------------------------------
    // 11. Connect buffers to descriptor sets
    // --------------------------------------------------

    if (!updateDescriptorSets(renderQueue))
    {
        cleanupVulkanResources();
        throw std::runtime_error(
            "Failed to update analytics descriptor sets."
        );
    }

    // --------------------------------------------------
    // 12. Create compute pipelines
    // --------------------------------------------------

    if (!createPipelines(histogramShader))
    {
        cleanupVulkanResources();
        throw std::runtime_error(
            "Failed to create analytics compute pipelines."
        );
    }

    std::cout
        << "Temperature histogram compute initialized successfully.\n";
}

TemperatureHistogramCompute::~TemperatureHistogramCompute()
{
    cleanupVulkanResources();
}

bool TemperatureHistogramCompute::createDescriptorLayouts()
{
    VkDescriptorSetLayoutBinding bindings[2]{};

    for (uint32_t i = 0; i < 2; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType =
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags =
            VK_SHADER_STAGE_COMPUTE_BIT;
        bindings[i].pImmutableSamplers = nullptr;
    }

    VkDescriptorSetLayoutCreateInfo createInfo{};
    createInfo.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    createInfo.bindingCount = 2;
    createInfo.pBindings = bindings;

    return vkCreateDescriptorSetLayout(
        device,
        &createInfo,
        nullptr,
        &histogramDescriptorLayout
    ) == VK_SUCCESS;
}

bool TemperatureHistogramCompute::createDescriptorPoolAndSets()
{
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = 2;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;

    if (vkCreateDescriptorPool(
        device,
        &poolInfo,
        nullptr,
        &descriptorPool) != VK_SUCCESS)
    {
        return false;
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &histogramDescriptorLayout;

    if (vkAllocateDescriptorSets(
        device,
        &allocInfo,
        &histogramDescriptorSet) != VK_SUCCESS)
    {
        return false;
    }

    return true;
}

bool TemperatureHistogramCompute::updateDescriptorSets(
    const VulkanBuffer& renderQueue)
{
    VkDescriptorBufferInfo bufferInfos[2]{};

    // Binding 0: Particle render queue
    bufferInfos[0] = {
        renderQueue.getBuffer(),
        0,
        static_cast<VkDeviceSize>(particleCount) * 48
    };

    // Binding 1: Histogram result buffer
    bufferInfos[1] = {
        histogramBuffer->getBuffer(),
        0,
        histogramBuffer->getSize()
    };

    VkWriteDescriptorSet writes[2]{};

    for (uint32_t i = 0; i < 2; ++i)
    {
        writes[i].sType =
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = histogramDescriptorSet;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType =
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &bufferInfos[i];
    }

    vkUpdateDescriptorSets(
        device,
        2,
        writes,
        0,
        nullptr
    );

    return true;
}

bool TemperatureHistogramCompute::createComputePipeline(
    const std::string& shaderPath,
    VkDescriptorSetLayout descriptorLayout,
    uint32_t pushConstantSize,
    VkPipelineLayout& pipelineLayout,
    VkPipeline& pipeline)
{
    VkShaderModule shaderModule = VK_NULL_HANDLE;

    try
    {
        const std::vector<char> code =
            readAnalyticsShader(shaderPath);

        VkShaderModuleCreateInfo shaderInfo{};
        shaderInfo.sType =
            VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        shaderInfo.codeSize = code.size();
        shaderInfo.pCode =
            reinterpret_cast<const uint32_t*>(code.data());

        if (vkCreateShaderModule(
            device,
            &shaderInfo,
            nullptr,
            &shaderModule) != VK_SUCCESS)
        {
            return false;
        }

        VkPushConstantRange pushRange{};
        pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        pushRange.offset = 0;
        pushRange.size = pushConstantSize;

        VkPipelineLayoutCreateInfo layoutInfo{};
        layoutInfo.sType =
            VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &descriptorLayout;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &pushRange;

        if (vkCreatePipelineLayout(
            device,
            &layoutInfo,
            nullptr,
            &pipelineLayout) != VK_SUCCESS)
        {
            vkDestroyShaderModule(device, shaderModule, nullptr);
            return false;
        }

        VkPipelineShaderStageCreateInfo stageInfo{};
        stageInfo.sType =
            VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        stageInfo.module = shaderModule;
        stageInfo.pName = "main";

        VkComputePipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType =
            VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        pipelineInfo.stage = stageInfo;
        pipelineInfo.layout = pipelineLayout;

        const VkResult result = vkCreateComputePipelines(
            device,
            VK_NULL_HANDLE,
            1,
            &pipelineInfo,
            nullptr,
            &pipeline
        );

        vkDestroyShaderModule(device, shaderModule, nullptr);
        shaderModule = VK_NULL_HANDLE;

        if (result != VK_SUCCESS)
        {
            vkDestroyPipelineLayout(
                device, pipelineLayout, nullptr
            );

            pipelineLayout = VK_NULL_HANDLE;
            return false;
        }

        return true;
    }
    catch (const std::exception& e)
    {
        if (shaderModule != VK_NULL_HANDLE)
            vkDestroyShaderModule(device, shaderModule, nullptr);

        if (pipelineLayout != VK_NULL_HANDLE)
        {
            vkDestroyPipelineLayout(
                device, pipelineLayout, nullptr
            );

            pipelineLayout = VK_NULL_HANDLE;
        }

        std::cerr
            << "Analytics pipeline creation failed: "
            << e.what() << '\n';

        return false;
    }
}

bool TemperatureHistogramCompute::createPipelines(
    const std::string& histogramShader)
{
    return createComputePipeline(
        histogramShader,
        histogramDescriptorLayout,
        sizeof(TemperatureHistogramPushConstants),
        histogramPipelineLayout,
        histogramPipeline
    );
}

void TemperatureHistogramCompute::cleanupVulkanResources()
{
    if (device == VK_NULL_HANDLE)
        return;

    // Destroy histogram compute pipeline
    if (histogramPipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(
            device,
            histogramPipeline,
            nullptr
        );
        histogramPipeline = VK_NULL_HANDLE;
    }

    // Destroy histogram pipeline layout
    if (histogramPipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(
            device,
            histogramPipelineLayout,
            nullptr
        );
        histogramPipelineLayout = VK_NULL_HANDLE;
    }

    // Destroy descriptor pool and its allocated sets
    if (descriptorPool != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(
            device,
            descriptorPool,
            nullptr
        );
        descriptorPool = VK_NULL_HANDLE;
    }

    // Destroy histogram descriptor set layout
    if (histogramDescriptorLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(
            device,
            histogramDescriptorLayout,
            nullptr
        );
        histogramDescriptorLayout = VK_NULL_HANDLE;
    }

    histogramDescriptorSet = VK_NULL_HANDLE;
}

bool TemperatureHistogramCompute::recordDispatch(
    VkCommandBuffer commandBuffer,
    float minTemperature,
    float maxTemperature)
{
    if (commandBuffer == VK_NULL_HANDLE ||
        histogramPipeline == VK_NULL_HANDLE ||
        histogramBuffer == nullptr ||
        !std::isfinite(minTemperature) ||
        !std::isfinite(maxTemperature) ||
        maxTemperature <= minTemperature)
    {
        return false;
    }

    // -----------------------------------------------
    // 1. Clear histogram and analytics results
    // -----------------------------------------------

    vkCmdFillBuffer(
        commandBuffer,
        histogramBuffer->getBuffer(),
        0,
        histogramBuffer->getSize(),
        0
    );

    // Transfer write -> compute shader read/write
    Sync::bufferBarrier(
        commandBuffer,
        histogramBuffer->getBuffer(),
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT |
        VK_ACCESS_2_SHADER_WRITE_BIT,
        0,
        histogramBuffer->getSize()
    );

    // -----------------------------------------------
    // 2. Build temperature histogram
    // -----------------------------------------------

    vkCmdBindPipeline(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        histogramPipeline
    );

    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        histogramPipelineLayout,
        0,
        1,
        &histogramDescriptorSet,
        0,
        nullptr
    );

    TemperatureHistogramPushConstants pushConstants{};
    pushConstants.particleCount = particleCount;
    pushConstants.minTemperature = minTemperature;
    pushConstants.maxTemperature = maxTemperature;

    vkCmdPushConstants(
        commandBuffer,
        histogramPipelineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(pushConstants),
        &pushConstants
    );

    vkCmdDispatch(
        commandBuffer,
        workgroupCount,
        1,
        1
    );

    return true;
}

bool TemperatureHistogramCompute::recordReadback(
    VkCommandBuffer commandBuffer)
{
    if (commandBuffer == VK_NULL_HANDLE ||
        !histogramBuffer ||
        !readbackBuffer)
    {
        return false;
    }

    // -----------------------------------------------
    // 1. Make histogram results available for transfer
    // -----------------------------------------------

    Sync::bufferBarrier(
        commandBuffer,
        histogramBuffer->getBuffer(),
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT,
        0,
        histogramBuffer->getSize()
    );

    // -----------------------------------------------
    // 2. Copy complete analytics result into readback
    // -----------------------------------------------

    VkBufferCopy histogramCopy{};
    histogramCopy.srcOffset = 0;
    histogramCopy.dstOffset = 0;
    histogramCopy.size = sizeof(TemperatureAnalyticsResult);

    vkCmdCopyBuffer(
        commandBuffer,
        histogramBuffer->getBuffer(),
        readbackBuffer->getBuffer(),
        1,
        &histogramCopy
    );

    // -----------------------------------------------
    // 3. Make copied data available to the host
    // -----------------------------------------------

    Sync::bufferBarrier(
        commandBuffer,
        readbackBuffer->getBuffer(),
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_HOST_BIT,
        VK_ACCESS_2_HOST_READ_BIT,
        0,
        readbackBuffer->getSize()
    );

    return true;
}

bool TemperatureHistogramCompute::getResults(
    TemperatureAnalyticsResult& result)
{
    if (!readbackBuffer ||
        readbackBuffer->getMappedPtr() == nullptr)
    {
        return false;
    }

    // Make GPU-written memory visible to the CPU.
    if (!readbackBuffer->invalidateMappedMemory())
    {
        return false;
    }

    std::memcpy(
        &result,
        readbackBuffer->getMappedPtr(),
        sizeof(TemperatureAnalyticsResult)
    );

    return true;
}
