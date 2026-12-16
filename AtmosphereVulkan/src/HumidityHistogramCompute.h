
#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <string>

#include "VulkanBuffer.h"

struct HumidityAnalyticsResult
{
    float minHumidity;
    float maxHumidity;
    uint32_t validCount;
    uint32_t padding;

    uint32_t bins[64];
};

static_assert(sizeof(HumidityAnalyticsResult) == 272);

struct HumidityHistogramPushConstants
{
    uint32_t particleCount;
    float minHumidity;
    float maxHumidity;
};

static_assert(sizeof(HumidityHistogramPushConstants) == 12);

class HumidityHistogramCompute
{
private:
    VkDevice device{ VK_NULL_HANDLE };

    uint32_t particleCount = 0;
    uint32_t workgroupCount = 0;

    // GPU buffers
    std::unique_ptr<VulkanBuffer> histogramBuffer;
    std::unique_ptr<VulkanBuffer> readbackBuffer;

    // Compute pipeline
    VkPipeline histogramPipeline{ VK_NULL_HANDLE };

    // Pipeline layout
    VkPipelineLayout histogramPipelineLayout{ VK_NULL_HANDLE };

    // Descriptor set layout
    VkDescriptorSetLayout histogramDescriptorLayout{ VK_NULL_HANDLE };

    // Descriptor pool and set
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

    bool createPipelines(const std::string& histogramShader);

    void cleanupVulkanResources();

public:
    HumidityHistogramCompute(
        VkDevice device,
        VkPhysicalDevice physicalDevice,
        const VulkanBuffer& renderQueue,
        uint32_t particleCount,
        const std::string& histogramShader
    );

    ~HumidityHistogramCompute();

    HumidityHistogramCompute(
        const HumidityHistogramCompute&
    ) = delete;

    HumidityHistogramCompute& operator=(
        const HumidityHistogramCompute&
        ) = delete;

    bool recordDispatch(
        VkCommandBuffer commandBuffer,
        float minHumidity,
        float maxHumidity
    );

    bool recordReadback(VkCommandBuffer commandBuffer);

    bool getResults(HumidityAnalyticsResult& result);

    uint32_t getWorkgroupCount() const
    {
        return workgroupCount;
    }

    uint32_t getParticleCount() const
    {
        return particleCount;
    }
};
