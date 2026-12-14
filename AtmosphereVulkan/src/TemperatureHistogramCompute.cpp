#include "TemperatureHistogramCompute.h"
#include "Synchronization.h"

#include <iostream>
#include <stdexcept>
#include <limits>
#include <vector>

#include <fstream>
#include <iterator>
#include <vector>
#include <cstring>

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
    const std::string& rangeShader,
    const std::string& finalizeShader,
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

    const VkDeviceSize partialBufferSize =
        static_cast<VkDeviceSize>(workgroupCount) *
        sizeof(TemperatureRangeResult);

    const VkDeviceSize finalBufferSize =
        sizeof(TemperatureRangeResult);

    const VkDeviceSize histogramBufferSize =
        sizeof(uint32_t) * 64;

    const VkDeviceSize readbackBufferSize =
        sizeof(TemperatureAnalyticsResult);

    if (workgroupCount >
        properties.limits.maxComputeWorkGroupCount[0])
    {
        throw std::runtime_error(
            "Temperature analytics exceeds compute dispatch limits."
        );
    }

    if (partialBufferSize >
        properties.limits.maxStorageBufferRange ||
        finalBufferSize >
        properties.limits.maxStorageBufferRange ||
        histogramBufferSize >
        properties.limits.maxStorageBufferRange ||
        requiredParticleSize >
        properties.limits.maxStorageBufferRange)
    {
        throw std::runtime_error(
            "Temperature analytics exceeds storage buffer limits."
        );
    }

    // --------------------------------------------------
    // 4. Create partial range buffer
    // --------------------------------------------------

    partialRangeBuffer = std::make_unique<VulkanBuffer>(
        device,
        physicalDevice,
        partialBufferSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        MemoryType::GpuOnly
    );

    // --------------------------------------------------
    // 5. Create final range buffer
    // --------------------------------------------------

    finalRangeBuffer = std::make_unique<VulkanBuffer>(
        device,
        physicalDevice,
        finalBufferSize,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        MemoryType::GpuOnly
    );

    // --------------------------------------------------
    // 6. Create histogram buffer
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
    // 7. Create CPU readback buffer
    // --------------------------------------------------

    readbackBuffer = std::make_unique<VulkanBuffer>(
        device,
        physicalDevice,
        readbackBufferSize,
        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        MemoryType::GpuToCpu
    );

    // --------------------------------------------------
    // 8. Validate allocations
    // --------------------------------------------------

    if (partialRangeBuffer->getBuffer() == VK_NULL_HANDLE ||
        finalRangeBuffer->getBuffer() == VK_NULL_HANDLE ||
        histogramBuffer->getBuffer() == VK_NULL_HANDLE ||
        readbackBuffer->getBuffer() == VK_NULL_HANDLE ||
        readbackBuffer->getMappedPtr() == nullptr)
    {
        throw std::runtime_error(
            "Failed to create temperature analytics buffers."
        );
    }

    std::cout
        << "Temperature analytics buffers created successfully.\n"
        << "Particle count: " << particleCount << "\n"
        << "Workgroup count: " << workgroupCount << "\n";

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

    if (!createPipelines(
        rangeShader,
        finalizeShader,
        histogramShader))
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
    auto createLayout =
        [this](uint32_t bindingCount,
            VkDescriptorSetLayout& layout) -> bool
        {
            std::vector<VkDescriptorSetLayoutBinding> bindings(
                bindingCount
            );

            for (uint32_t i = 0; i < bindingCount; ++i)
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
            createInfo.bindingCount = bindingCount;
            createInfo.pBindings = bindings.data();

            return vkCreateDescriptorSetLayout(
                device,
                &createInfo,
                nullptr,
                &layout
            ) == VK_SUCCESS;
        };

    if (!createLayout(2, rangeDescriptorLayout))
        return false;

    if (!createLayout(2, finalizeDescriptorLayout))
        return false;

    if (!createLayout(3, histogramDescriptorLayout))
        return false;

    return true;
}


bool TemperatureHistogramCompute::createDescriptorPoolAndSets()
{
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = 7;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 3;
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

    VkDescriptorSetLayout layouts[] = {
        rangeDescriptorLayout,
        finalizeDescriptorLayout,
        histogramDescriptorLayout
    };

    VkDescriptorSet sets[3]{};

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool;
    allocInfo.descriptorSetCount = 3;
    allocInfo.pSetLayouts = layouts;

    if (vkAllocateDescriptorSets(
        device,
        &allocInfo,
        sets) != VK_SUCCESS)
    {
        return false;
    }

    rangeDescriptorSet = sets[0];
    finalizeDescriptorSet = sets[1];
    histogramDescriptorSet = sets[2];

    return true;
}


bool TemperatureHistogramCompute::updateDescriptorSets(
    const VulkanBuffer& renderQueue)
{
    VkDescriptorBufferInfo bufferInfos[7]{};

    // Range shader
    bufferInfos[0] = {
        renderQueue.getBuffer(),
        0,
        static_cast<VkDeviceSize>(particleCount) * 48
    };

    bufferInfos[1] = {
        partialRangeBuffer->getBuffer(),
        0,
        partialRangeBuffer->getSize()
    };

    // Finalize shader
    bufferInfos[2] = {
        partialRangeBuffer->getBuffer(),
        0,
        partialRangeBuffer->getSize()
    };

    bufferInfos[3] = {
        finalRangeBuffer->getBuffer(),
        0,
        finalRangeBuffer->getSize()
    };

    // Histogram shader
    bufferInfos[4] = {
        renderQueue.getBuffer(),
        0,
        static_cast<VkDeviceSize>(particleCount) * 48
    };

    bufferInfos[5] = {
        finalRangeBuffer->getBuffer(),
        0,
        finalRangeBuffer->getSize()
    };

    bufferInfos[6] = {
        histogramBuffer->getBuffer(),
        0,
        histogramBuffer->getSize()
    };

    VkWriteDescriptorSet writes[7]{};

    for (uint32_t i = 0; i < 7; ++i)
    {
        writes[i].sType =
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType =
            VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &bufferInfos[i];
    }

    // Range descriptor set
    writes[0].dstSet = rangeDescriptorSet;
    writes[0].dstBinding = 0;

    writes[1].dstSet = rangeDescriptorSet;
    writes[1].dstBinding = 1;

    // Finalize descriptor set
    writes[2].dstSet = finalizeDescriptorSet;
    writes[2].dstBinding = 0;

    writes[3].dstSet = finalizeDescriptorSet;
    writes[3].dstBinding = 1;

    // Histogram descriptor set
    writes[4].dstSet = histogramDescriptorSet;
    writes[4].dstBinding = 0;

    writes[5].dstSet = histogramDescriptorSet;
    writes[5].dstBinding = 1;

    writes[6].dstSet = histogramDescriptorSet;
    writes[6].dstBinding = 2;

    vkUpdateDescriptorSets(
        device,
        7,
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
    const std::string& rangeShader,
    const std::string& finalizeShader,
    const std::string& histogramShader)
{
    constexpr uint32_t PUSH_CONSTANT_SIZE = sizeof(uint32_t);

    if (!createComputePipeline(
        rangeShader,
        rangeDescriptorLayout,
        PUSH_CONSTANT_SIZE,
        rangePipelineLayout,
        rangePipeline))
    {
        return false;
    }

    if (!createComputePipeline(
        finalizeShader,
        finalizeDescriptorLayout,
        PUSH_CONSTANT_SIZE,
        finalizePipelineLayout,
        finalizePipeline))
    {
        return false;
    }

    if (!createComputePipeline(
        histogramShader,
        histogramDescriptorLayout,
        PUSH_CONSTANT_SIZE,
        histogramPipelineLayout,
        histogramPipeline))
    {
        return false;
    }

    return true;
}


void TemperatureHistogramCompute::cleanupVulkanResources()
{
    if (device == VK_NULL_HANDLE)
        return;

    if (rangePipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, rangePipeline, nullptr);
        rangePipeline = VK_NULL_HANDLE;
    }

    if (finalizePipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, finalizePipeline, nullptr);
        finalizePipeline = VK_NULL_HANDLE;
    }

    if (histogramPipeline != VK_NULL_HANDLE)
    {
        vkDestroyPipeline(device, histogramPipeline, nullptr);
        histogramPipeline = VK_NULL_HANDLE;
    }

    if (rangePipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(device, rangePipelineLayout, nullptr);
        rangePipelineLayout = VK_NULL_HANDLE;
    }

    if (finalizePipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(device, finalizePipelineLayout, nullptr);
        finalizePipelineLayout = VK_NULL_HANDLE;
    }

    if (histogramPipelineLayout != VK_NULL_HANDLE)
    {
        vkDestroyPipelineLayout(device, histogramPipelineLayout, nullptr);
        histogramPipelineLayout = VK_NULL_HANDLE;
    }

    if (descriptorPool != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorPool(device, descriptorPool, nullptr);
        descriptorPool = VK_NULL_HANDLE;
    }

    if (rangeDescriptorLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(device, rangeDescriptorLayout, nullptr);
        rangeDescriptorLayout = VK_NULL_HANDLE;
    }

    if (finalizeDescriptorLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(device, finalizeDescriptorLayout, nullptr);
        finalizeDescriptorLayout = VK_NULL_HANDLE;
    }

    if (histogramDescriptorLayout != VK_NULL_HANDLE)
    {
        vkDestroyDescriptorSetLayout(device, histogramDescriptorLayout, nullptr);
        histogramDescriptorLayout = VK_NULL_HANDLE;
    }

    rangeDescriptorSet = VK_NULL_HANDLE;
    finalizeDescriptorSet = VK_NULL_HANDLE;
    histogramDescriptorSet = VK_NULL_HANDLE;
}


bool TemperatureHistogramCompute::recordDispatch(
    VkCommandBuffer commandBuffer)
{
    if (commandBuffer == VK_NULL_HANDLE ||
        rangePipeline == VK_NULL_HANDLE ||
        finalizePipeline == VK_NULL_HANDLE ||
        histogramPipeline == VK_NULL_HANDLE)
    {
        return false;
    }

    // -----------------------------------------------
    // 1. Temperature range reduction
    // -----------------------------------------------

    vkCmdBindPipeline(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        rangePipeline
    );

    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        rangePipelineLayout,
        0,
        1,
        &rangeDescriptorSet,
        0,
        nullptr
    );

    vkCmdPushConstants(
        commandBuffer,
        rangePipelineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(particleCount),
        &particleCount
    );

    vkCmdDispatch(
        commandBuffer,
        workgroupCount,
        1,
        1
    );

    // Partial results: compute write -> compute read
    Sync::bufferBarrier(
        commandBuffer,
        partialRangeBuffer->getBuffer(),
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT,
        0,
        partialRangeBuffer->getSize()
    );

    // -----------------------------------------------
    // 2. Finalize global temperature range
    // -----------------------------------------------

    vkCmdBindPipeline(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        finalizePipeline
    );

    vkCmdBindDescriptorSets(
        commandBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        finalizePipelineLayout,
        0,
        1,
        &finalizeDescriptorSet,
        0,
        nullptr
    );

    const uint32_t finalizeCount = workgroupCount;

    vkCmdPushConstants(
        commandBuffer,
        finalizePipelineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(finalizeCount),
        &finalizeCount
    );

    vkCmdDispatch(
        commandBuffer,
        1,
        1,
        1
    );

    // Final range: compute write -> compute read
    Sync::bufferBarrier(
        commandBuffer,
        finalRangeBuffer->getBuffer(),
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT,
        0,
        finalRangeBuffer->getSize()
    );

    // -----------------------------------------------
    // 3. Clear histogram counters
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
    // 4. Build temperature histogram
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

    vkCmdPushConstants(
        commandBuffer,
        histogramPipelineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(particleCount),
        &particleCount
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
        !finalRangeBuffer ||
        !histogramBuffer ||
        !readbackBuffer)
    {
        return false;
    }

    // -----------------------------------------------
    // 1. Make compute results available for transfer
    // -----------------------------------------------

    Sync::bufferBarrier(
        commandBuffer,
        finalRangeBuffer->getBuffer(),
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
        VK_ACCESS_2_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        VK_ACCESS_2_TRANSFER_READ_BIT,
        0,
        finalRangeBuffer->getSize()
    );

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
    // 2. Copy final range into readback buffer
    // -----------------------------------------------

    VkBufferCopy rangeCopy{};
    rangeCopy.srcOffset = 0;
    rangeCopy.dstOffset = 0;
    rangeCopy.size = sizeof(TemperatureRangeResult);

    vkCmdCopyBuffer(
        commandBuffer,
        finalRangeBuffer->getBuffer(),
        readbackBuffer->getBuffer(),
        1,
        &rangeCopy
    );

    // -----------------------------------------------
    // 3. Copy histogram bins into readback buffer
    // -----------------------------------------------

    VkBufferCopy histogramCopy{};
    histogramCopy.srcOffset = 0;
    histogramCopy.dstOffset = sizeof(TemperatureRangeResult);
    histogramCopy.size = sizeof(uint32_t) * 64;

    vkCmdCopyBuffer(
        commandBuffer,
        histogramBuffer->getBuffer(),
        readbackBuffer->getBuffer(),
        1,
        &histogramCopy
    );

    // -----------------------------------------------
    // 4. Make copied data available to the host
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
