
#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <string>

#include "VulkanBuffer.h"

struct WindSpeedAnalyticsResult
{
    uint32_t bins[64];
};
static_assert(sizeof(WindSpeedAnalyticsResult) == 256);

struct WindSpeedHistogramPushConstants
{
    uint32_t particleCount;
    float minSpeed;
    float maxSpeed;
};

class WindSpeedHistogramCompute
{
private:
    VkDevice device{ VK_NULL_HANDLE };

    uint32_t particleCount = 0;
    uint32_t workgroupCount = 0;

    // GPU buffers
    std::unique_ptr<VulkanBuffer> histogramBuffer;
    std::unique_ptr<VulkanBuffer> readbackBuffer;

    // Compute pipelines
    VkPipeline histogramPipeline{ VK_NULL_HANDLE };

    // Pipeline layouts
    VkPipelineLayout histogramPipelineLayout{ VK_NULL_HANDLE };

    // Descriptor set layouts
    VkDescriptorSetLayout histogramDescriptorLayout{ VK_NULL_HANDLE };

    // Descriptor pool and sets
    VkDescriptorPool descriptorPool{ VK_NULL_HANDLE };

    VkDescriptorSet histogramDescriptorSet{ VK_NULL_HANDLE };

    bool createDescriptorLayouts();
    bool createDescriptorPoolAndSets();
    bool updateDescriptorSets(const VulkanBuffer& renderQueue);

    bool createComputePipeline(
        const std::string& shaderPath,
        VkDescriptorSetLayout descriptorLayout,
        uint32_t pushConstantSize,
        VkPipelineLayout& pipelineLayout,
        VkPipeline& pipeline
    );

    bool createPipelines(
        const std::string& histogramShader
    );

    void cleanupVulkanResources();

public:
    WindSpeedHistogramCompute(
        VkDevice device,
        VkPhysicalDevice physicalDevice,
        const VulkanBuffer& renderQueue,
        uint32_t particleCount,
        const std::string& histogramShader
    );

    ~WindSpeedHistogramCompute();

    WindSpeedHistogramCompute(
        const WindSpeedHistogramCompute&
    ) = delete;

    WindSpeedHistogramCompute& operator=(
        const WindSpeedHistogramCompute&
        ) = delete;

    // Records all three compute stages.
    bool recordDispatch(
        VkCommandBuffer commandBuffer,
        float minSpeed,
        float maxSpeed
    );

    // Copies GPU results into the CPU-readable buffer.
    bool recordReadback(VkCommandBuffer commandBuffer);

    // Call only after GPU execution and required synchronization.
    bool getResults(WindSpeedAnalyticsResult& result);

    uint32_t getWorkgroupCount() const
    {
        return workgroupCount;
    }

    uint32_t getParticleCount() const
    {
        return particleCount;
    }
};
