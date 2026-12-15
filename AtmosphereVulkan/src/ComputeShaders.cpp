#include "ComputeShaders.h"
#include "VulkanBuffer.h" // Keep if ComputeShaders.h only forward-declares VulkanBuffer
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

std::vector<char> readFile(const std::string& filename)
{
    std::ifstream file(filename, std::ios::ate | std::ios::binary);

    if (!file.is_open())
    {
        throw std::runtime_error("Failed to open SPV shader file: " + filename);
    }

    size_t fileSize = static_cast<size_t>(file.tellg());

    std::vector<char> buffer(fileSize);

    file.seekg(0);

    file.read(buffer.data(), fileSize);

    file.close();

    return buffer;
}


ComputeShaders::ComputeShaders(
    VkDevice device,
    const std::vector<const VulkanBuffer*>& buffers,
    const std::string& spvFileName
): device(device)
{
    // --------------------------------------------------
    // 1. Validate input buffers
    // --------------------------------------------------

    // particle_copy.comp requires exactly two buffers:
    // binding 0 = input
    // binding 1 = output

    if (buffers.size() != 2)
    {
        std::cout << "\033[31mCopy compute shader requires exactly two buffers.\n";
        throw std::invalid_argument(
            "Copy compute shader requires exactly two buffers."
        );
    }

    for (const VulkanBuffer* buffer : buffers)
    {
        if (buffer == nullptr ||
            buffer->getBuffer() == VK_NULL_HANDLE ||
            buffer->getSize() == 0)
        {
            throw std::invalid_argument("Invalid compute buffer.");
        }
    }

    // --------------------------------------------------
    // 2. Create descriptor pool
    // --------------------------------------------------

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = 2;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;

    VkResult result = vkCreateDescriptorPool(
        device,
        &poolInfo,
        nullptr,
        &descriptorPool
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create copy descriptor pool.");

    // --------------------------------------------------
    // 3. Create descriptor set layout
    // --------------------------------------------------

    VkDescriptorSetLayoutBinding bindings[2]{};

    for (uint32_t i = 0; i < 2; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        bindings[i].pImmutableSamplers = nullptr;
    }

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 2;
    layoutInfo.pBindings = bindings;

    result = vkCreateDescriptorSetLayout(
        device,
        &layoutInfo,
        nullptr,
        &descriptorSetLayout
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create copy descriptor layout.");

    // --------------------------------------------------
    // 4. Allocate one descriptor set
    // --------------------------------------------------

    VkDescriptorSetAllocateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    setInfo.descriptorPool = descriptorPool;
    setInfo.descriptorSetCount = 1;
    setInfo.pSetLayouts = &descriptorSetLayout;

    result = vkAllocateDescriptorSets(
        device,
        &setInfo,
        &descriptorSets[0]
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to allocate copy descriptor set.");

    // --------------------------------------------------
    // 5. Update descriptor set
    // --------------------------------------------------

    VkDescriptorBufferInfo bufferInfos[2]{};
    VkWriteDescriptorSet writes[2]{};

    for (uint32_t i = 0; i < 2; ++i)
    {
        bufferInfos[i].buffer = buffers[i]->getBuffer();
        bufferInfos[i].offset = 0;
        bufferInfos[i].range = buffers[i]->getSize();

        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descriptorSets[0];
        writes[i].dstBinding = i;
        writes[i].dstArrayElement = 0;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &bufferInfos[i];
    }

    vkUpdateDescriptorSets(
        device,
        2,
        writes,
        0,
        nullptr
    );

    // --------------------------------------------------
    // 6. Create pipeline layout
    // --------------------------------------------------

    // The copy shader has no push constants.

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &descriptorSetLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 0;
    pipelineLayoutInfo.pPushConstantRanges = nullptr;

    result = vkCreatePipelineLayout(
        device,
        &pipelineLayoutInfo,
        nullptr,
        &pipeLineLayout
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create copy pipeline layout.");

    // --------------------------------------------------
    // 7. Load shader
    // --------------------------------------------------

    auto shaderCode = readFile(spvFileName);

    if (shaderCode.empty() ||
        shaderCode.size() % sizeof(uint32_t) != 0)
    {
        throw std::runtime_error("Invalid copy SPIR-V shader file.");
    }

    VkShaderModuleCreateInfo shaderModuleInfo{};
    shaderModuleInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shaderModuleInfo.codeSize = shaderCode.size();
    shaderModuleInfo.pCode =
        reinterpret_cast<const uint32_t*>(shaderCode.data());

    VkShaderModule shaderModule = VK_NULL_HANDLE;

    result = vkCreateShaderModule(
        device,
        &shaderModuleInfo,
        nullptr,
        &shaderModule
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create copy shader module.");

    // --------------------------------------------------
    // 8. Create compute pipeline
    // --------------------------------------------------

    VkPipelineShaderStageCreateInfo shaderStageInfo{};
    shaderStageInfo.sType =
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    shaderStageInfo.module = shaderModule;
    shaderStageInfo.pName = "main";

    VkComputePipelineCreateInfo computePipelineInfo{};
    computePipelineInfo.sType =
        VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    computePipelineInfo.layout = pipeLineLayout;
    computePipelineInfo.stage = shaderStageInfo;

    result = vkCreateComputePipelines(
        device,
        VK_NULL_HANDLE,
        1,
        &computePipelineInfo,
        nullptr,
        &pipeLine
    );

    vkDestroyShaderModule(device, shaderModule, nullptr);

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create copy compute pipeline.");

    std::cout << "Copy Compute Pipeline created successfully\n";
}


ComputeShaders::ComputeShaders(
    VkDevice device,
    const VulkanBuffer& bufferA,
    const VulkanBuffer& bufferB,
    const VulkanBuffer& bufferC,
    const VulkanBuffer& renderQueue,
    const VulkanBuffer& indirectDrawBuffer,
    const std::string& spvFileName) : device(device)
{
    // --------------------------------------------------
    // 1. Prepare the three buffer combinations (4 bindings per set)
    // --------------------------------------------------
    
    const VulkanBuffer* bufferCombinations[3][4] =
    {
        { &bufferA, &bufferB, &renderQueue, &indirectDrawBuffer },
        { &bufferB, &bufferC, &renderQueue, &indirectDrawBuffer },
        { &bufferC, &bufferA, &renderQueue, &indirectDrawBuffer }
    };

    // --------------------------------------------------
    // 2. Create descriptor pool
    // --------------------------------------------------

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = 12; // 4 bindings x 3 descriptor sets

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 3;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;

    VkResult result = vkCreateDescriptorPool(
        device,
        &poolInfo,
        nullptr,
        &descriptorPool
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create descriptor pool.");
    
    // --------------------------------------------------
    // 3. Create descriptor set layout
    // --------------------------------------------------
    
    VkDescriptorSetLayoutBinding bindings[4]{};

    for (uint32_t i = 0; i < 4; ++i)
    {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        bindings[i].pImmutableSamplers = nullptr;
    }

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 4;
    layoutInfo.pBindings = bindings;

    result = vkCreateDescriptorSetLayout(
        device,
        &layoutInfo,
        nullptr,
        &descriptorSetLayout
    );


    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create descriptor set layout.");

    // --------------------------------------------------
    // 4. Allocate three descriptor sets
    // --------------------------------------------------

    VkDescriptorSetLayout layouts[3] =
    {
        descriptorSetLayout,
        descriptorSetLayout,
        descriptorSetLayout
    };

    VkDescriptorSetAllocateInfo setInfo{};
    setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    setInfo.descriptorPool = descriptorPool;
    setInfo.descriptorSetCount = 3;
    setInfo.pSetLayouts = layouts;

    result = vkAllocateDescriptorSets(
        device,
        &setInfo,
        descriptorSets
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to allocate descriptor sets.");

    // --------------------------------------------------
    // 5. Update all three descriptor sets
    // --------------------------------------------------

    VkDescriptorBufferInfo bufferInfos[3][4]{};
    VkWriteDescriptorSet writes[12]{};

    uint32_t writeIndex = 0;

    for (uint32_t setIndex = 0; setIndex < 3; ++setIndex)
    {
        for (uint32_t binding = 0; binding < 4; ++binding)
        {
            const VulkanBuffer& buffer =
                *bufferCombinations[setIndex][binding];

            bufferInfos[setIndex][binding].buffer = buffer.getBuffer();
            bufferInfos[setIndex][binding].offset = 0;
            bufferInfos[setIndex][binding].range = buffer.getSize();

            VkWriteDescriptorSet& write = writes[writeIndex++];

            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = descriptorSets[setIndex];
            write.dstBinding = binding;
            write.dstArrayElement = 0;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &bufferInfos[setIndex][binding];
        }
    }

    vkUpdateDescriptorSets(
        device,
        12,
        writes,
        0,
        nullptr
    );

    // --------------------------------------------------
    // 6. Create pipeline layout with push constants
    // --------------------------------------------------
    VkPushConstantRange pushConstantRange{};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = sizeof(ComputePushConstants);

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &descriptorSetLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pushConstantRange;

    result = vkCreatePipelineLayout(
        device,
        &pipelineLayoutInfo,
        nullptr,
        &pipeLineLayout
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create pipeline layout.");

    // --------------------------------------------------
    // 7. Load compute shader
    // --------------------------------------------------

    auto shaderCode = readFile(spvFileName);

    if (shaderCode.empty() || shaderCode.size() % sizeof(uint32_t) != 0)
        throw std::runtime_error("Invalid SPIR-V shader file.");

    VkShaderModuleCreateInfo shaderModuleInfo{};
    shaderModuleInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shaderModuleInfo.codeSize = shaderCode.size();
    shaderModuleInfo.pCode =
        reinterpret_cast<const uint32_t*>(shaderCode.data());

    VkShaderModule shaderModule = VK_NULL_HANDLE;

    result = vkCreateShaderModule(
        device,
        &shaderModuleInfo,
        nullptr,
        &shaderModule
    );

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create shader module.");

    // --------------------------------------------------
    // 8. Create compute pipeline
    // --------------------------------------------------

    VkPipelineShaderStageCreateInfo shaderStageInfo{};
    shaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    shaderStageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    shaderStageInfo.module = shaderModule;
    shaderStageInfo.pName = "main";

    VkComputePipelineCreateInfo computePipelineInfo{};
    computePipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    computePipelineInfo.layout = pipeLineLayout;
    computePipelineInfo.stage = shaderStageInfo;

    result = vkCreateComputePipelines(
        device,
        VK_NULL_HANDLE,
        1,
        &computePipelineInfo,
        nullptr,
        &pipeLine
    );

    vkDestroyShaderModule(device, shaderModule, nullptr);

    if (result != VK_SUCCESS)
        throw std::runtime_error("Failed to create compute pipeline.");
}

ComputeShaders::~ComputeShaders()
{
    if (pipeLine != VK_NULL_HANDLE) {
        vkDestroyPipeline(device, pipeLine, nullptr);
        std::cout << "pipeLine Destroyed.\n";
    }
   
    if (pipeLineLayout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device, pipeLineLayout, nullptr);
        std::cout << "pipeLine layout Destroyed.\n";
    }
    
    if (descriptorPool != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device, descriptorPool, nullptr);
        std::cout << "Descriptor Pool Destroyed.\n";
    }
   
    if (descriptorSetLayout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device, descriptorSetLayout, nullptr);
        std::cout << "Descriptor Set layout Destroyed.\n";
    }
    
}

VkDescriptorSet ComputeShaders::getDescriptorSet(uint32_t index) const
{
    if (index >= 3)
        throw std::out_of_range("Invalid descriptor set index.");

    return descriptorSets[index];
}

void ComputeShaders::recordDispatch(
    VkCommandBuffer cmdBuffer,
    uint32_t descriptorSetIndex,
    const ComputePushConstants& uniforms,
    uint32_t groupX,
    uint32_t groupY,
    uint32_t groupZ)
{
    if (descriptorSetIndex >= 3)
        throw std::out_of_range("Invalid descriptor set index.");

    vkCmdBindPipeline(
        cmdBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        pipeLine
    );

    vkCmdBindDescriptorSets(
        cmdBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        pipeLineLayout,
        0,
        1,
        &descriptorSets[descriptorSetIndex],
        0,
        nullptr
    );

    vkCmdPushConstants(
        cmdBuffer,
        pipeLineLayout,
        VK_SHADER_STAGE_COMPUTE_BIT,
        0,
        sizeof(uniforms),
        &uniforms
    );

    vkCmdDispatch(cmdBuffer, groupX, groupY, groupZ);
}

// Existing copy-test dispatch
void ComputeShaders::recordDispatch(
    VkCommandBuffer cmdBuffer,
    uint32_t groupX,
    uint32_t groupY,
    uint32_t groupZ)
{
    vkCmdBindPipeline(
        cmdBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        pipeLine
    );

    vkCmdBindDescriptorSets(
        cmdBuffer,
        VK_PIPELINE_BIND_POINT_COMPUTE,
        pipeLineLayout,
        0,
        1,
        &descriptorSets[0],
        0,
        nullptr
    );

    vkCmdDispatch(cmdBuffer, groupX, groupY, groupZ);
}
