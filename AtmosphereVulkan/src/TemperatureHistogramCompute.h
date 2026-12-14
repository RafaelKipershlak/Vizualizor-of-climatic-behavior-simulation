
#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <memory>
#include <string>

#include "VulkanBuffer.h"

struct TemperatureRangeResult
{
    float minTemperature;
    float maxTemperature;
    uint32_t validCount;
    uint32_t padding;
};

static_assert(sizeof(TemperatureRangeResult) == 16);

struct TemperatureAnalyticsResult
{
    float minTemperature;
    float maxTemperature;
    uint32_t validCount;
    uint32_t padding;

    uint32_t bins[64];
};

static_assert(sizeof(TemperatureAnalyticsResult) == 272);

struct TemperatureRangePushConstants
{
    uint32_t particleCount;
};

struct TemperatureFinalizePushConstants
{
    uint32_t workgroupCount;
};

class TemperatureHistogramCompute
{
private:
    VkDevice device{ VK_NULL_HANDLE };

    uint32_t particleCount = 0;
    uint32_t workgroupCount = 0;

    // GPU buffers
    std::unique_ptr<VulkanBuffer> partialRangeBuffer;
    std::unique_ptr<VulkanBuffer> finalRangeBuffer;
    std::unique_ptr<VulkanBuffer> histogramBuffer;
    std::unique_ptr<VulkanBuffer> readbackBuffer;

    // Compute pipelines
    VkPipeline rangePipeline{ VK_NULL_HANDLE };
    VkPipeline finalizePipeline{ VK_NULL_HANDLE };
    VkPipeline histogramPipeline{ VK_NULL_HANDLE };

    // Pipeline layouts
    VkPipelineLayout rangePipelineLayout{ VK_NULL_HANDLE };
    VkPipelineLayout finalizePipelineLayout{ VK_NULL_HANDLE };
    VkPipelineLayout histogramPipelineLayout{ VK_NULL_HANDLE };

    // Descriptor set layouts
    VkDescriptorSetLayout rangeDescriptorLayout{ VK_NULL_HANDLE };
    VkDescriptorSetLayout finalizeDescriptorLayout{ VK_NULL_HANDLE };
    VkDescriptorSetLayout histogramDescriptorLayout{ VK_NULL_HANDLE };

    // Descriptor pool and sets
    VkDescriptorPool descriptorPool{ VK_NULL_HANDLE };

    VkDescriptorSet rangeDescriptorSet{ VK_NULL_HANDLE };
    VkDescriptorSet finalizeDescriptorSet{ VK_NULL_HANDLE };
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
        const std::string& rangeShader,
        const std::string& finalizeShader,
        const std::string& histogramShader
    );

    void cleanupVulkanResources();

public:
    TemperatureHistogramCompute(
        VkDevice device,
        VkPhysicalDevice physicalDevice,
        const VulkanBuffer& renderQueue,
        uint32_t particleCount,
        const std::string& rangeShader,
        const std::string& finalizeShader,
        const std::string& histogramShader
    );

    ~TemperatureHistogramCompute();

    TemperatureHistogramCompute(
        const TemperatureHistogramCompute&
    ) = delete;

    TemperatureHistogramCompute& operator=(
        const TemperatureHistogramCompute&
        ) = delete;

    // Records all three compute stages.
    bool recordDispatch(VkCommandBuffer commandBuffer);

    // Copies GPU results into the CPU-readable buffer.
    bool recordReadback(VkCommandBuffer commandBuffer);

    // Call only after GPU execution and required synchronization.
    bool getResults(TemperatureAnalyticsResult& result);

    uint32_t getWorkgroupCount() const
    {
        return workgroupCount;
    }

    uint32_t getParticleCount() const
    {
        return particleCount;
    }
};
