#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
#include <array>

class VulkanBuffer;

struct ComputePushConstants
{
    std::array<std::array<float, 4>, 6> frustumPlanes; // 96 bytes (offset 0)
    float alpha;                                       //  4 bytes (offset 96)
    uint32_t particleCount;                            //  4 bytes (offset 100)
    float renderScale;                                 // 4 bytes (offset 104)
};

static_assert(sizeof(ComputePushConstants) == 108);

class ComputeShaders
{
private:
    VkDevice device{ VK_NULL_HANDLE };

    VkPipeline pipeLine{ VK_NULL_HANDLE };
    VkPipelineLayout pipeLineLayout{ VK_NULL_HANDLE };

    // Descriptor sets:
    // 0: A -> B
    // 1: B -> C
    // 2: C -> A
    VkDescriptorSet descriptorSets[3]{
        VK_NULL_HANDLE,
        VK_NULL_HANDLE,
        VK_NULL_HANDLE
    };

    VkDescriptorPool descriptorPool{ VK_NULL_HANDLE };
    VkDescriptorSetLayout descriptorSetLayout{ VK_NULL_HANDLE };

public:
    // Existing copy shader constructor
    ComputeShaders(
        VkDevice device,
        const std::vector<const VulkanBuffer*>& buffers,
        const std::string& spvFileName
    );
    /*
    // New interpolation constructor
    ComputeShaders(
        VkDevice device,
        const VulkanBuffer& bufferA,
        const VulkanBuffer& bufferB,
        const VulkanBuffer& bufferC,
        const VulkanBuffer& renderQueue,
        const std::string& spvFileName
    );
    */
    // New interpolation constructor that also takes an indirect draw buffer
    ComputeShaders(
        VkDevice device,
        const VulkanBuffer& bufferA,
        const VulkanBuffer& bufferB,
        const VulkanBuffer& bufferC,
        const VulkanBuffer& renderQueue,
        const VulkanBuffer& indirectDrawBuffer,
        const std::string& spvFileName
    );

    ~ComputeShaders();

    ComputeShaders(const ComputeShaders&) = delete;
    ComputeShaders& operator=(const ComputeShaders&) = delete;

    VkPipeline getPipeline() const { return pipeLine; }
    VkPipelineLayout getPipelineLayout() const { return pipeLineLayout; }

    VkDescriptorSet getDescriptorSet(uint32_t index) const;

    // Interpolation dispatch
    void recordDispatch(
        VkCommandBuffer cmdBuffer,
        uint32_t descriptorSetIndex,
        const ComputePushConstants& uniforms,
        uint32_t groupX,
        uint32_t groupY = 1,
        uint32_t groupZ = 1
    );

    // Existing copy-test dispatch (no push constants)
    void recordDispatch(
        VkCommandBuffer cmdBuffer,
        uint32_t groupX,
        uint32_t groupY = 1,
        uint32_t groupZ = 1
    );
};
