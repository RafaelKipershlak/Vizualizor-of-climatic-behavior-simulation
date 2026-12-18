#pragma once
#include <vulkan/vulkan.h>
#include <cstdint> // For uint32_t
#include <vector>
#include <iostream>
#include <array>

class VulkanSetup
{
    public:
        // Number of independent upload operations allowed in flight.
        static constexpr uint32_t UPLOAD_SLOT_COUNT = 2;

    private:
        VkInstance instance{ VK_NULL_HANDLE };
        uint32_t deviceCount = 0;
        VkPhysicalDevice physicalGPU{ VK_NULL_HANDLE };
        uint32_t queueFamilyCount = 0;

        uint32_t graphicsFamily = UINT32_MAX;
        uint32_t computeFamily  = UINT32_MAX;
        uint32_t transferFamily = UINT32_MAX;

        VkDevice device{ VK_NULL_HANDLE };
        VkQueue graphicsQueue{ VK_NULL_HANDLE };
        VkQueue computeQueue{ VK_NULL_HANDLE };
        VkQueue transferQueue{ VK_NULL_HANDLE };

        VkCommandPool commandPool{ VK_NULL_HANDLE };
        VkCommandPool computeCommandPool = VK_NULL_HANDLE;
        VkCommandPool transferCommandPool{ VK_NULL_HANDLE };

        // Multi-command buffer management
        std::vector<VkCommandBuffer> commandBuffers;
        std::vector<VkCommandBuffer> computeCommandBuffers;

        // Analytics
        VkCommandBuffer analyticsCommandBuffer = VK_NULL_HANDLE;
        VkFence analyticsFence = VK_NULL_HANDLE;
        bool analyticsSubmissionFailed = false;
        bool analyticsRecording = false;
        bool analyticsCommandBufferReady = false;

        // Each upload slot owns its own command buffer and completion fence.
        std::array<VkCommandBuffer, VulkanSetup::UPLOAD_SLOT_COUNT > uploadCommandBuffers{};
        std::array<VkFence, VulkanSetup::UPLOAD_SLOT_COUNT > uploadFences{};

        uint32_t activeIndex{ 0 };

    public:
        VulkanSetup(uint32_t extensionCount = 0, const char** extensions = nullptr); // Constructor
        ~VulkanSetup(); // Destructor to destroy instance

        // Deleted copy constructors to prevent handle duplication
        VulkanSetup(const VulkanSetup&) = delete;
        VulkanSetup& operator=(const VulkanSetup&) = delete;

        // Allocate N command buffers (e.g., up to 3)
        bool createCommandBuffers(uint32_t count = 3);
        bool createComputeCommandBuffers(uint32_t count = 3);

        // Command Recording API
        bool StartRecording(uint32_t bufferIndex = 0);
        bool StopRecording(uint32_t bufferIndex = 0);

        void submitCommandBuffer(
            uint32_t bufferIndex = 0,
            VkSemaphore waitSemaphore = VK_NULL_HANDLE,
            VkSemaphore signalSemaphore = VK_NULL_HANDLE,
            VkFence fence= VK_NULL_HANDLE
        );

        bool StartComputeRecording(uint32_t bufferIndex = 0);
        bool StopComputeRecording(uint32_t bufferIndex = 0);

        void submitComputeCommandBuffer(
            uint32_t bufferIndex = 0,
            VkSemaphore waitSemaphore = VK_NULL_HANDLE,
            VkSemaphore signalSemaphore = VK_NULL_HANDLE,
            VkFence fence = VK_NULL_HANDLE
        );

        bool createAnalyticsCommandBuffer();
        bool createAnalyticsFence();

        bool StartAnalyticsRecording();
        bool StopAnalyticsRecording();
        bool submitAnalyticsCommandBuffer();

        bool waitForAnalyticsCompletion();

        // =====================================================
        // Getter Functions
        // =====================================================

        // Vulkan Handles
        VkInstance getInstance() const noexcept { return instance; }
        VkPhysicalDevice getPhysicalDevice() const noexcept { return physicalGPU; }
        VkDevice getDevice() const noexcept { return device; }

        VkQueue getGraphicsQueue() const noexcept { return graphicsQueue; }
        VkQueue getComputeQueue() const noexcept { return computeQueue; }
        VkQueue getTransferQueue() const noexcept { return transferQueue; }

        VkCommandPool getCommandPool() const noexcept { return commandPool; }
        VkCommandPool getTransferCommandPool() const noexcept { return transferCommandPool; }
        // Access specific command buffer
        VkCommandBuffer getCommandBuffer(uint32_t index = 0) const noexcept {
            if (index < commandBuffers.size()) {
                return commandBuffers[index];
            }
            std::cout << "Error: Command buffer index out of bounds!\n";
            return VK_NULL_HANDLE;
        }

        // Metadata & Queue Indices
        uint32_t getGraphicsFamily() const noexcept { return graphicsFamily; }
        uint32_t getComputeFamily() const noexcept { return computeFamily; }
        uint32_t getTransferFamily() const noexcept { return transferFamily; }
        uint32_t getDeviceCount() const noexcept { return deviceCount; }
        uint32_t getQueueFamilyCount() const noexcept { return queueFamilyCount; }
        uint32_t getCommandBuffersCount() const noexcept { return commandBuffers.size(); }

        VkCommandBuffer getAnalyticsCommandBuffer() const
        {
            return analyticsCommandBuffer;
        }

        VkFence getAnalyticsFence() const
        {
            return analyticsFence;
        }

        VkCommandPool getComputeCommandPool() const noexcept
        {
            return computeCommandPool;
        }

        VkCommandBuffer getComputeCommandBuffer(uint32_t index = 0) const noexcept
        {
            if (index < computeCommandBuffers.size())
                return computeCommandBuffers[index];

            std::cout << "Error: Compute command buffer index out of bounds!\n";
            return VK_NULL_HANDLE;
        }

        uint32_t getComputeCommandBuffersCount() const noexcept
        {
            return static_cast<uint32_t>(computeCommandBuffers.size());
        }

        /**
         * @brief Returns the command buffer belonging to an upload slot.
         *
         * @param slotIndex Index of the requested upload slot.
         * @return Its command buffer, or VK_NULL_HANDLE if the index is invalid.
         */
        VkCommandBuffer getUploadCommandBuffer(uint32_t slotIndex) const noexcept
        {
            if (slotIndex >= UPLOAD_SLOT_COUNT)
                return VK_NULL_HANDLE;

            return uploadCommandBuffers[slotIndex];
        }

        /**
         * @brief Returns the fence belonging to an upload slot.
         *
         * @param slotIndex Index of the requested upload slot.
         * @return Its fence, or VK_NULL_HANDLE if the index is invalid.
         */
        VkFence getUploadFence(uint32_t slotIndex) const noexcept
        {
            if (slotIndex >= UPLOAD_SLOT_COUNT)
                return VK_NULL_HANDLE;

            return uploadFences[slotIndex];
        }

        /**
          * @brief Allocates a primary upload command buffer for a specified slot.
          *
          * @param slotIndex Index of the upload slot.
          * @return true if allocation succeeds; otherwise, false.
          */
        bool createUploadCommandBuffer(uint32_t slotIndex);


        /**
         * @brief Creates a signaled completion fence for a specified upload slot.
         *
         * @param slotIndex Index of the upload slot.
         * @return true if creation succeeds; otherwise, false.
         */
        bool createUploadFence(uint32_t slotIndex);
        
        /**
          * @brief Begins recording commands into an upload slot.
          *
          * Waits for that slot's previous upload to finish before reusing its
          * command buffer.
          *
          * @param slotIndex Index of the upload slot.
          * @return true if recording begins successfully; otherwise, false.
          */
        bool StartUploadRecording(uint32_t slotIndex);

        /**
         * @brief Ends recording of an upload slot's command buffer.
         *
         * @param slotIndex Index of the upload slot.
         * @return true if recording ends successfully; otherwise, false.
         */
        bool StopUploadRecording(uint32_t slotIndex);

        /**
         * @brief Submits an upload slot's command buffer to the graphics queue.
         *
         * Its fence is reset before submission and signals when the upload finishes.
         *
         * @param slotIndex Index of the upload slot.
         * @return true if submission succeeds; otherwise, false.
         */
        bool submitUploadCommandBuffer(uint32_t slotIndex);

        /**
         * @brief Checks whether an upload slot has completed its previous submission.
         *
         * @param slotIndex Index of the upload slot to check.
         * @return VK_SUCCESS if the slot is ready, VK_NOT_READY if its upload
         *         is still running, or an error code if the query fails.
         */
        VkResult getUploadFenceStatus(uint32_t slotIndex) const;

        /**
         * @brief Attempts to start recording an upload command buffer without waiting.
         *
         * @param slotIndex Index of the upload slot to use.
         *
         * @return VK_SUCCESS if recording started successfully,
         *         VK_NOT_READY if the previous upload is still running,
         *         or another Vulkan error code if an operation failed.
         */
        VkResult TryStartUploadRecording(uint32_t slotIndex);
};

